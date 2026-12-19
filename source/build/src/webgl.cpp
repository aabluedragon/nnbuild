#if defined(__EMSCRIPTEN__) && defined(USE_OPENGL)

#include <GL/gl.h>
#include <GLES3/gl3.h>
#include <SDL2/SDL.h>

#include <cstring>

namespace
{
struct WebBackbuffer
{
    GLuint framebuffer, color, depthStencil;
    GLsizei width, height;
};

WebBackbuffer backbuffer;

void bindFramebuffer(GLenum target, GLuint framebuffer)
{
    glBindFramebuffer(target, framebuffer ? framebuffer : backbuffer.framebuffer);
}

void clearDepth(GLdouble value)
{
    glClearDepthf(static_cast<GLfloat>(value));
}

void depthRange(GLdouble nearValue, GLdouble farValue)
{
    glDepthRangef(static_cast<GLfloat>(nearValue), static_cast<GLfloat>(farValue));
}

GLint previousArrayBuffer;

void begin(GLenum mode)
{
    // Legacy GL's immediate vertices live in CPU memory. Emscripten uses
    // a temporary VBO for them only when the caller's array buffer is unbound.
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &previousArrayBuffer);
    if (previousArrayBuffer)
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBegin(mode);
}

void end()
{
    glEnd();
    if (previousArrayBuffer)
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(previousArrayBuffer));
}

void rect(GLint x1, GLint y1, GLint x2, GLint y2)
{
    begin(GL_TRIANGLE_FAN);
    glVertex2f(x1, y1);
    glVertex2f(x2, y1);
    glVertex2f(x2, y2);
    glVertex2f(x1, y2);
    end();
}
}

void buildgl_webDestroyBackbuffer()
{
    glDeleteFramebuffers(1, &backbuffer.framebuffer);
    glDeleteRenderbuffers(1, &backbuffer.color);
    glDeleteRenderbuffers(1, &backbuffer.depthStencil);
    backbuffer = {};
}

bool buildgl_webSetBackbuffer(int width, int height)
{
    if (backbuffer.width == width && backbuffer.height == height)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, backbuffer.framebuffer);
        return true;
    }

    buildgl_webDestroyBackbuffer();
    glGenFramebuffers(1, &backbuffer.framebuffer);
    glGenRenderbuffers(1, &backbuffer.color);
    glGenRenderbuffers(1, &backbuffer.depthStencil);
    if (!backbuffer.framebuffer || !backbuffer.color || !backbuffer.depthStencil)
        return false;

    glBindFramebuffer(GL_FRAMEBUFFER, backbuffer.framebuffer);

    glBindRenderbuffer(GL_RENDERBUFFER, backbuffer.color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, backbuffer.color);

    glBindRenderbuffer(GL_RENDERBUFFER, backbuffer.depthStencil);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, backbuffer.depthStencil);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return false;

    backbuffer.width = width;
    backbuffer.height = height;
    return true;
}

void buildgl_webPresentBackbuffer()
{
    if (!backbuffer.framebuffer)
        return;

    // The browser can composite the canvas between engine calls, for example
    // when the game polls input between the scene and a menu. Only copy the
    // completed picture to the visible framebuffer.
    GLint previousRead, previousDraw;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (scissor)
        glDisable(GL_SCISSOR_TEST);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, backbuffer.framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, backbuffer.width, backbuffer.height,
                      0, 0, backbuffer.width, backbuffer.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousRead));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousDraw));
    if (scissor)
        glEnable(GL_SCISSOR_TEST);
}

void *buildgl_webGetProcAddress(const char *name)
{
    // The Emscripten GL emulation implements these legacy calls, but EGL's
    // proc-address table doesn't list them. Link them directly in web builds.
    if (!std::strcmp(name, "glFogf")) return reinterpret_cast<void *>(glFogf);
    if (!std::strcmp(name, "glFogfv")) return reinterpret_cast<void *>(glFogfv);
    if (!std::strcmp(name, "glFogi")) return reinterpret_cast<void *>(glFogi);
    if (!std::strcmp(name, "glTexEnvf")) return reinterpret_cast<void *>(glTexEnvf);
    if (!std::strcmp(name, "glClearDepth")) return reinterpret_cast<void *>(clearDepth);
    if (!std::strcmp(name, "glDepthRange")) return reinterpret_cast<void *>(depthRange);
    if (!std::strcmp(name, "glBegin")) return reinterpret_cast<void *>(begin);
    if (!std::strcmp(name, "glEnd")) return reinterpret_cast<void *>(end);
    if (!std::strcmp(name, "glRecti")) return reinterpret_cast<void *>(rect);
    if (!std::strcmp(name, "glBindFramebuffer") || !std::strcmp(name, "glBindFramebufferEXT"))
        return reinterpret_cast<void *>(bindFramebuffer);
    return SDL_GL_GetProcAddress(name);
}

#endif

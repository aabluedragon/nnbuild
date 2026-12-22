#if defined(__EMSCRIPTEN__) && defined(USE_OPENGL)

#include <GL/gl.h>
#include <GLES3/gl3.h>
#include <SDL2/SDL.h>

#include <cstring>

namespace
{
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

// WebGL has no accumulation buffer, and the GL emulation no glAccum: the
// pointer was null, and Blood's blur of a dizzy view (the Delirium Shroom,
// which a player also gets on a kneeling death in a bloodbath) called it and
// stopped the game in the browser. Nothing is accumulated: no blur.
void accum(GLenum, GLfloat)
{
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
    if (!std::strcmp(name, "glAccum")) return reinterpret_cast<void *>(accum);
    if (!std::strcmp(name, "glBindFramebufferEXT")) return SDL_GL_GetProcAddress("glBindFramebuffer");
    return SDL_GL_GetProcAddress(name);
}

#endif

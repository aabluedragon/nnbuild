#pragma once

#include "glad/glad.h"

// Texture names and GL_TEXTURE_2D enables are distinct state on each
// texture unit. Buffer bindings belong to the context (and, for indices,
// the current VAO). Build uses one VAO. The web stream restores it before
// returning to the engine.
struct BuildGLBindings
{
    struct Unit
    {
        GLuint image, volume, rectangle;
        unsigned char enabled;
    };

    Unit units[GL_TEXTURE16 - GL_TEXTURE0];
    GLuint vertices, indices;

    // A cached zero means unknown. A caller unbinding a target must always
    // reach GL, even just after switching renderers.
    static bool bind(GLuint &current, GLuint next)
    {
        if (next && current == next)
            return false;
        current = next;
        return true;
    }

    bool bindTexture(unsigned unit, GLenum target, GLuint id)
    {
        if (unit >= sizeof(units) / sizeof(units[0]))
            return true;
        switch (target)
        {
            case GL_TEXTURE_2D: return bind(units[unit].image, id);
            case GL_TEXTURE_3D: return bind(units[unit].volume, id);
            case GL_TEXTURE_RECTANGLE_ARB: return bind(units[unit].rectangle, id);
            default: return true;
        }
    }

    bool bindBuffer(GLenum target, GLuint id)
    {
        switch (target)
        {
            case GL_ARRAY_BUFFER: return bind(vertices, id);
            case GL_ELEMENT_ARRAY_BUFFER: return bind(indices, id);
            default: return true;
        }
    }

    // Deleted names can be reissued immediately, for example on a map or
    // video mode change. Forget them on every unit, including inactive ones.
    void forgetTexture(GLuint id)
    {
        for (auto &unit : units)
        {
            if (unit.image == id) unit.image = 0;
            if (unit.volume == id) unit.volume = 0;
            if (unit.rectangle == id) unit.rectangle = 0;
        }
    }

    void forgetBuffer(GLuint id)
    {
        if (vertices == id) vertices = 0;
        if (indices == id) indices = 0;
    }
};

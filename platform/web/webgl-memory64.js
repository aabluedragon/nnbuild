addToLibrary({
    $nnWebGLMemory64__deps: ['$GLEmulation', '$GLImmediateSetup'],
    $nnWebGLMemory64__force: true,
    $nnWebGLMemory64__postset: 'nnWebGLMemory64();',
    $nnWebGLMemory64: function () {
        // Emscripten 7.0.1's legacy GL wrapper returns cached string pointers
        // as Numbers. Both direct GL imports and EGL lookups require BigInts.
        const getString = _glGetString;
        _glGetString = _emscripten_glGetString = name => BigInt(getString(name) || 0);
    },
});

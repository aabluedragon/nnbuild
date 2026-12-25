addToLibrary({
    // SDL returns a const char * from its beforeunload handler, even for
    // an empty response. Memory64 returns a BigInt and UTF8ToString indexes
    // a typed array with a Number. Convert at this boundary, just as on GL.
    $registerBeforeUnloadEventCallback__deps: [
        '$JSEvents', '$findEventTarget', '$UTF8ToString', '$nnWebGLMemory64',
    ],
    $registerBeforeUnloadEventCallback: function (target, userData, useCapture, callbackfunc, eventTypeId, eventTypeString) {
        return JSEvents.registerOrRemoveHandler({
            target: findEventTarget(target), userData, useCapture, callbackfunc, eventTypeId, eventTypeString,
            handlerFunc(event) {
                const ptr = {{{ makeDynCall('pipp', 'callbackfunc') }}}(eventTypeId, 0, userData);
                const message = ptr && UTF8ToString(Number(ptr));
                if (!message) return;
                event.preventDefault();
                event.returnValue = message;
                return message;
            },
        });
    },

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

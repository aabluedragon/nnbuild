// The classic Polymost stream has one interleaved buffer and the same two
// attributes for thousands of consecutive draws. Keep those bindings in a
// private WebGL2 VAO. The normal GL translator still owns all matrix changes,
// fog, models, KEX vertex colors and the first draw after any layout change.
addToLibrary({
    nnb_web_drawPoly__deps: ['$GLImmediateSetup', '$GL'],
    nnb_web_drawPoly: function (buffer, first, count, vertices) {
        const im = GLImmediate, r = im.currentRenderer, gl = GLctx;
        if (!r || im.modifiedClientAttributes || im.stride !== 20 ||
            im.totalEnabledClientAttributes !== 2 ||
            !im.enabledClientAttributes[im.VERTEX] || !im.enabledClientAttributes[im.TEXTURE0] ||
            gl.currentArrayBufferBinding !== buffer || GL.programs[GL.currProgram] !== r.program ||
            !r.hasTextures || !r.hasColor || r.positionLocation < 0 || r.texCoordLocations[0] < 0 ||
            r.modelViewMatrixVersion !== im.matrixVersion[0] ||
            r.projectionMatrixVersion !== im.matrixVersion[1] ||
            (r.textureMatrixLocations[0] && r.textureMatrixVersion[2] !== im.matrixVersion[2]))
            return 0;

        const vbo = GL.buffers[buffer];
        if (r.nnbStreamBuffer !== vbo) {
            if (r.nnbStreamArray) gl.deleteVertexArray(r.nnbStreamArray);
            r.nnbStreamArray = gl.createVertexArray();
            if (!r.nnbStreamArray) return 0;
            r.nnbStreamBuffer = vbo;
            gl.bindVertexArray(r.nnbStreamArray);
            gl.vertexAttribPointer(r.positionLocation, 3, gl.FLOAT, false, 20, 0);
            gl.vertexAttribPointer(r.texCoordLocations[0], 2, gl.FLOAT, false, 20, 12);
            gl.enableVertexAttribArray(r.positionLocation);
            gl.enableVertexAttribArray(r.texCoordLocations[0]);
        } else {
            gl.bindVertexArray(r.nnbStreamArray);
        }
        gl.vertexAttrib4fv(r.colorLocation, im.clientColor);
        gl.bufferSubData(gl.ARRAY_BUFFER, first * 20, HEAPF32, Number(vertices) / 4, count * 5);
        gl.drawArrays(gl.TRIANGLE_FAN, first, count);
        // The legacy GL renderer uses the default VAO. Never leave our stream
        // bound for a following model, voxel, HUD or immediate-mode draw.
        gl.bindVertexArray(null);
        return 1;
    },
});

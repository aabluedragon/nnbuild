// Input mapping without a real touchscreen or a pointer lock permission.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';
const page = readFileSync(new URL('../../platform/web/index.html', import.meta.url), 'utf8');
const part = (a, b) => page.slice(page.indexOf(a), page.indexOf(b, page.indexOf(a)));
const axes = vm.runInNewContext(part('function padAxes(', '// A tablet in desktop-site mode') + '\npadAdapter');

test('an Android landscape screen does not turn a horizontal touchpad stroke into pitch', () => {
    const adapt = axes();
    for (const angle of [90, 270, -90, 0, 180]) {
        for (const [x, y] of [[11, 0], [0, -20], [-6, 8]]) {
            const e = {movementX:x, movementY:y};
            adapt(e, true, 'auto', angle);
            assert.deepEqual([e.movementX, e.movementY], [x, y]);
        }
    }
});

test('independent cursor motion can identify a driver with exchanged axes', () => {
    const adapt = axes();
    for (let i=0; i<=8; ++i)
        adapt({clientX:i*6, clientY:4, movementX:0, movementY:6}, false, 'auto', 90);
    for (const [mode, angle, x, y] of [['auto',90,8,2], ['0',90,2,8], ['90',90,8,-2],
                                       ['270',90,-8,2], ['auto',0,2,8], ['swap',0,8,2]]) {
        const e = {movementX:2, movementY:8};
        adapt(e, true, mode, angle);
        assert.deepEqual([e.movementX, e.movementY], [x, y]);
    }
    const e = {movementX:0, movementY:13, sourceCapabilities:{firesTouchEvents:true}};
    adapt(e, true, 'swap', 90);
    assert.deepEqual([e.movementX, e.movementY], [0, 13]);
});

test('locked mouse counts reach the game once regardless of canvas scaling', () => {
    const calls = [], canvas = { width:640, clientWidth:1440 };
    const ctx = {
        Module:{_nnb_web_mouse_move:(...args)=>{ calls.push(args); return 1; }},
        document:{pointerLockElement:canvas}, started:true, stopped:false, restarting:false,
    };
    const move = vm.runInNewContext(part('function lockedMouseMove(', "$('canvas').addEventListener") +
                                    '\nlockedMouseMove', ctx);
    let captured = 0;
    const ev = {currentTarget:canvas, movementX:-1, movementY:0, stopImmediatePropagation(){ captured++; }};
    move(ev);
    canvas.clientWidth = 320;
    move({...ev, movementX:1, movementY:-1});
    assert.deepEqual(calls, [[-1,0],[1,-1]]);
    assert.equal(captured, 2);
    move({...ev, sourceCapabilities:{firesTouchEvents:true}});
    ctx.document.pointerLockElement = null;
    move(ev);
    assert.equal(calls.length, 2);
    ctx.document.pointerLockElement = canvas;
    ctx.Module._nnb_web_mouse_move = () => 0; // menu or loss of focus
    move(ev);
    delete ctx.Module._nnb_web_mouse_move; // cached older engine
    move(ev);
    assert.equal(captured, 2);
});

test('menu input keeps both endpoints, real mouse, short taps and cancellation', () => {
    const events = [], listeners = {};
    const canvas = {getBoundingClientRect:()=>({left:10,top:40,right:330,bottom:240,width:320,height:200}), focus(){}};
    const ctx = vm.createContext({
        Module:{_nnb_web_menu_pointer:(...args)=>events.push(args)},
        $:()=>canvas, window:{addEventListener:(type,fn)=>listeners[type]=fn},
        started:true, stopped:false, restarting:false, pointerWanted:()=>true,
    });
    vm.runInContext('let pointer=null;\n' + part('function pointerEvent(', 'function releaseTouches()'), ctx);
    vm.runInContext('pointerStart({clientX:42,clientY:100});pointerEnd({clientX:170,clientY:240})', ctx);
    assert.deepEqual(events.splice(0), [[.1,.3,1,1],[.5,1,0,1]]);
    vm.runInContext('pointerStart({clientX:42,clientY:140});pointerRelease(pointer)',ctx);
    assert.deepEqual(events.splice(0), [[.1,.5,1,1],[.1,.5,-2,1]]);
    const ev = {target:canvas,button:0,clientX:90,clientY:80,stopImmediatePropagation(){},preventDefault(){}};
    listeners.mousedown(ev);
    listeners.mousemove({...ev, clientX:250});
    listeners.mouseup({...ev, target:{}, clientX:410});
    assert.deepEqual(events, [[.25,.2,1,0],[.75,.2,-1,0],[1.25,.2,0,0]]);
});

// Input mapping without a real touchscreen or a pointer lock permission.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';
const page = readFileSync(new URL('../../platform/web/index.html', import.meta.url), 'utf8');
const part = (a, b) => page.slice(page.indexOf(a), page.indexOf(b, page.indexOf(a)));
const axes = vm.runInNewContext(part('function padAxes(', '// A tablet in desktop-site mode') + '\npadAdapter');
const lockedMotion = vm.runInNewContext(part('function lockedMotion(', 'const lockedInput =') + '\nlockedMotion');
const preferDeviceMouse = vm.runInNewContext(part('function preferDeviceMouse(', '// (The mouse stays') + '\npreferDeviceMouse');
const keyboardViewport = vm.runInNewContext(part('function keyboardViewport(', '// Where the picture leaves') + '\nkeyboardViewport');

test('the game fits above the keyboard with a resized, panned or overlaid viewport', () => {
    const area = (height, visual, keyboard) => ({...keyboardViewport(840, height, visual, keyboard)});
    const dock = {left:0, top:180, width:840, height:210, right:840, bottom:390};
    const open = {x:0, y:0, w:840, h:180};
    assert.deepEqual(area(390), {x:0, y:0, w:840, h:390});
    assert.deepEqual(area(180), open);                         // resized layout
    assert.deepEqual(area(390, {height:180}), open);           // visual viewport only
    assert.deepEqual(area(390, undefined, dock), open);       // overlay
    assert.deepEqual(area(180, {height:180}, dock), open);    // no double deduction
    assert.deepEqual(area(390, {offsetLeft:10, offsetTop:20, width:820, height:200}, dock),
                     {x:10, y:20, w:820, h:160});
    assert.deepEqual(area(390, undefined, {left:530, top:35, width:310, height:300, right:840, bottom:335}),
                     {x:0, y:0, w:530, h:390});
});

test('device pointer lock falls back only for unsupported options', async () => {
    for (const reason of ['ok', 'legacy', 'NotSupportedError', 'TypeError', 'NotAllowedError']) {
        const calls = [];
        const canvas = {requestPointerLock(opts) {
            assert.equal(this, canvas);
            calls.push(opts?.unadjustedMovement);
            if (!opts || reason === 'ok') return Promise.resolve();
            if (reason === 'legacy') return;
            if (reason === 'TypeError') throw new TypeError();
            return Promise.reject({name:reason});
        }};
        let rawLocks = 0;
        preferDeviceMouse(canvas, () => { rawLocks++; });
        if (reason === 'NotAllowedError') {
            await assert.rejects(canvas.requestPointerLock(), {name:reason});
            assert.deepEqual(calls, [true]);
        } else {
            await canvas.requestPointerLock();
            await canvas.requestPointerLock();
            assert.deepEqual(calls, reason === 'ok' || reason === 'legacy' ? [true, true] : [true, undefined, undefined]);
        }
        assert.equal(rawLocks, reason === 'ok' ? 2 : 0);
    }
});

test('locked mouse removes an isolated recenter without losing the surrounding turn', () => {
    for (const sign of [-1, 1]) {
        const m = lockedMotion();
        const turn = (timeStamp, movementX, movementY=0, batch) => {
            const event = {timeStamp, movementX, movementY};
            if (batch) m.observe({...event, getCoalescedEvents:()=>batch.map(([movementX,movementY])=>({movementX,movementY}))});
            const move = m.read(event, 1824, 1090);
            return [move.movementX,move.movementY];
        };
        assert.deepEqual(turn(0, 7*sign), [7*sign,0]);
        assert.deepEqual(turn(8, 6*sign), [6*sign,0]);
        assert.deepEqual(turn(16, 713*sign), [0,0]);
        assert.deepEqual(turn(24, 4*sign), [4*sign,0]);
        assert.deepEqual(turn(32, 0, 406*sign), [0,0]);
        assert.deepEqual(turn(36, 1004*sign), [0,0]);
        assert.deepEqual(turn(38, 430*sign), [0,0]);
        assert.deepEqual(turn(40, 1000*sign, 4, [[7*sign,3],[992*sign,0],[sign,1]]), [8*sign,4]);
        // A fast sweep batched into a screen-sized movement stays intact.
        assert.deepEqual(turn(48, 720*sign, 0, Array(12).fill([60*sign,0])), [720*sign,0]);
        assert.deepEqual(turn(56, 730*sign), [730*sign,0]);
        assert.deepEqual(turn(180, 713*sign), [713*sign,0]);
        m.reset();
        turn(184, 0);
        turn(192, 0);
        assert.deepEqual(turn(200, -713*sign), [-713*sign,0]);
    }
});

test('rejected reports alone cannot keep a sustained turn muted', () => {
    // With no coalesced events a whole frame can arrive as one large
    // delta. Only accepted movement can establish the preceding gesture.
    for (const sign of [-1, 1]) {
        const m = lockedMotion();
        const turn = (timeStamp, x) => m.read({movementX:sign*x, movementY:0, timeStamp}, 1824, 1090).movementX;
        turn(0, 4);
        turn(16, 5);
        assert.equal(turn(32, 500), 0);
        for (let t = 48; t <= 160; t += 16) assert.equal(turn(t, 500), sign*500);
        assert.equal(turn(176, 3), sign*3);
    }
});

test('a frame total can be larger than any one device report', () => {
    // At 60 fps a 250 Hz mouse delivered 85, 85, 86 and 85 counts
    // together. A browser without getCoalescedEvents exposes only 341.
    for (const sign of [-1, 1]) {
        const m = lockedMotion();
        const frame = (timeStamp, x, individual=false) => {
            const ev = {movementX:x*sign, movementY:0, timeStamp};
            m.observe(individual ? {...ev, getCoalescedEvents:()=>[ev]} : ev);
            return m.read(ev, 1830, 1153).movementX;
        };
        frame(4300, 8);
        frame(4316, 8);
        frame(4334, 9);
        assert.equal(frame(4350, 341), sign*341);
        assert.equal(frame(4366, 341), sign*341);
        m.reset();
        frame(5000, 8);
        frame(5016, 9);
        assert.equal(frame(5032, 341, true), 0);
        assert.equal(frame(5040, 713), 0);
    }
});

test('slow frames keep real motion on both sides of a single bad device report', () => {
    const m = lockedMotion();
    const batch = (end, xs) => {
        const reports = xs.map((movementX, i) => ({movementX, movementY:1, timeStamp:end - 8*(xs.length-1-i)}));
        const ev = {movementX:xs.reduce((a,b)=>a+b), movementY:xs.length, timeStamp:end};
        m.observe({...ev, getCoalescedEvents:()=>reports});
        const move = m.read(ev, 1920, 1080);
        return [move.movementX,move.movementY];
    };
    assert.deepEqual(batch(32, [5,4,3,2]), [14,4]);
    assert.deepEqual(batch(64, [2,3,-713,4]), [9,3]);
    assert.deepEqual(batch(96, [350,390,80,40]), [860,4]);
    // The first report after a break could be a real flick.
    assert.deepEqual(batch(250, [-713,-2,-3]), [-718,3]);
});

test('a slow Ion Fury frame still establishes motion before the next report', () => {
    const m = lockedMotion();
    const move = (timeStamp, movementX) => ({timeStamp, movementX, movementY:0});
    m.read(move(10676, 8), 1830, 1153);
    m.read(move(10699, 11), 1830, 1153);
    const frame = move(10751, 25);
    m.observe({...frame, getCoalescedEvents:()=>[
        move(10707,4), move(10715,4), move(10723,4), move(10731,4),
        move(10739,4), move(10747,3), move(10751,2),
    ]});
    assert.equal(m.read(frame, 1830, 1153).movementX, 25);
    assert.equal(m.read(move(10760, 713), 1830, 1153).movementX, 0);
    assert.equal(m.read(move(10768, 4), 1830, 1153).movementX, 4);
});

test('a long batch of small reports cannot mask a warp in the next frame', () => {
    // Chrome traces at 125 and 250 Hz. The first warp shared a
    // pointermove with the next real report.
    for (const sign of [-1, 1]) {
        const m = lockedMotion();
        const send = (end, xs, ms) => {
            const move = (timeStamp, x) => ({timeStamp, movementX:sign*x, movementY:0});
            const ev = move(end, xs.reduce((sum, x) => sum + x));
            const reports = xs.map((x, i) => move(end - ms[i], x));
            m.observe({...ev, getCoalescedEvents:()=>reports});
            return m.read(ev, 1830, 1153).movementX;
        };
        assert.equal(send(5009, [10,9,9,9,9,10,9,9,9,9,10,9,9,9,9,10,9,9,2],
            [69,65,61,57,53,49,45,41,37,33,29,25,21,17,13,9,5,1,0]), 168*sign);
        assert.equal(send(5022, [713,9], [4,0]), 9*sign);
        assert.equal(send(11727, [18,19,18,18,19,18,19,18,18,7], [65,59,50,43,34,27,17,11,3,0]), 172*sign);
        assert.equal(send(11735, [713], [0]), 0);
        assert.equal(send(14329, [19,9,9,9,9,10,9,9,18,10,9,9,9,9,10,9,9,2],
            [66,64,61,56,53,49,44,41,32,29,24,21,15,11,9,4,1,0]), 177*sign);
        assert.equal(send(14337, [713], [0]), 0);
    }
});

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
        lockedInput:lockedMotion(), rawMouse:false, innerWidth:1440, innerHeight:900,
        document:{pointerLockElement:canvas}, started:true, stopped:false, restarting:false,
    };
    const move = vm.runInNewContext(part('function lockedMouseMove(', "$('canvas').addEventListener") +
                                    '\nlockedMouseMove', ctx);
    let captured = 0;
    const ev = {currentTarget:canvas, timeStamp:0, movementX:-1, movementY:0, stopImmediatePropagation(){ captured++; }};
    move(ev);
    canvas.clientWidth = 320;
    move({...ev, timeStamp:8, movementX:1, movementY:-1});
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
    ctx.Module._nnb_web_mouse_move = (x,y) => { calls.push([x,y]); return 1; };
    ctx.rawMouse = true;
    move({...ev, timeStamp:16, movementX:713});
    assert.deepEqual(calls.at(-1), [713,0]);
    assert.equal(captured, 3);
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

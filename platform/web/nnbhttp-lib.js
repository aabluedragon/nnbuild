// The web build's requests to web servers (source/build/include/nnbhttp.h), by
// the browser's fetch. An Emscripten "JavaScript library", like webnet-lib.js.
//
// The page may have begun a request before the program was there: it puts it
// into Module.nnbHttpEarly[url] (nnbHttpBegin in index.html makes such ones),
// and the program goes on with that one.
addToLibrary({
  $NNBHttp: {
    all: [],

    // { status, size, done: 0 running, 1 done, -1 failed, parts, have, error, abort }
    begin(url, method, headers, body, from, to = -1, maxBytes = 0, followRedirects = true) {
      const r = { status: 0, size: -1, done: 0, parts: [], have: 0, error: '', abort: new AbortController() };
      const head = new Headers(headers);
      if (from >= 0) head.set('Range', `bytes=${from}-${to >= 0 ? to - 1 : ''}`);
      (async () => {
        // (A demo in the browser's store may have grown since.)
        const a = await fetch(url, { method, headers: head, body, signal: r.abort.signal,
          redirect: followRedirects ? 'follow' : 'error', cache: from >= 0 ? 'no-store' : /\.dmo($|\?)/.test(url) ? 'no-cache' : 'default' });
        r.headers = a.headers;
        if (a.headers.has('Content-Length') && !a.headers.has('Content-Encoding')) r.size = Number(a.headers.get('Content-Length'));
        r.status = a.status;
        if (a.body) {
          const reader = a.body.getReader();
          let received = 0;
          for (;;) {
            const { done, value } = await reader.read();
            if (done) break;
            received += value.length;
            if (maxBytes > 0 && received > maxBytes) {
              r.abort.abort();
              throw new Error('response too large');
            }
            r.parts.push(value);
            r.have += value.length;
          }
        }
        r.done = 1;
      })().catch(error => { r.error = String(error && error.message || error); r.done = -1; });
      return r;
    },
  },

  nnb_http_start__deps: ['$NNBHttp', '$UTF8ToString'],
  nnb_http_start__sig: 'ippppiddii',
  nnb_http_start: (urlPtr, methodPtr, headersPtr, bodyPtr, bodySize, from, to, maxBytes, followRedirects) => {
    const url = UTF8ToString(urlPtr), method = UTF8ToString(methodPtr);
    const early = Module['nnbHttpEarly'];
    let r = null;
    if (early && method === 'GET' && from < 0 && !maxBytes && followRedirects && early[url]) {
      r = early[url];
      delete early[url];
    } else {
      const headers = UTF8ToString(headersPtr).split('\n').filter(Boolean).map(line => {
        const colon = line.indexOf(':');
        return [line.slice(0, colon).trim(), line.slice(colon + 1).trim()];
      });
      r = NNBHttp.begin(url, method, headers, bodySize ? HEAPU8.slice(bodyPtr, bodyPtr + bodySize) : undefined, from, to, maxBytes, followRedirects);
    }
    let id = NNBHttp.all.indexOf(null);
    if (id < 0) id = NNBHttp.all.length;
    NNBHttp.all[id] = r;
    return id;
  },

  nnb_http_status__deps: ['$NNBHttp'],
  nnb_http_status__sig: 'ii',
  nnb_http_status: id => NNBHttp.all[id].status,

  nnb_http_done__deps: ['$NNBHttp'],
  nnb_http_done__sig: 'ii',
  nnb_http_done: id => NNBHttp.all[id].done,

  nnb_http_size__deps: ['$NNBHttp'],
  nnb_http_size__sig: 'di',
  nnb_http_size: id => NNBHttp.all[id].size,

  // (The browser shows a page of another site only some of them.)
  nnb_http_header__deps: ['$NNBHttp', '$UTF8ToString', '$stringToUTF8'],
  nnb_http_header__sig: 'vippi',
  nnb_http_header: (id, name, to, size) => {
    const headers = NNBHttp.all[id].headers;
    stringToUTF8(headers && headers.get(UTF8ToString(name)) || '', to, size);
  },

  nnb_http_have__deps: ['$NNBHttp'],
  nnb_http_have__sig: 'ii',
  nnb_http_have: id => NNBHttp.all[id].have,

  nnb_http_take__deps: ['$NNBHttp'],
  nnb_http_take__sig: 'vip',
  nnb_http_take: (id, to) => {
    const r = NNBHttp.all[id];
    for (const part of r.parts) { HEAPU8.set(part, to); to += part.length; }
    r.parts = [];
    r.have = 0;
  },

  nnb_http_error__deps: ['$NNBHttp', '$stringToUTF8'],
  nnb_http_error__sig: 'vipi',
  nnb_http_error: (id, to, size) => stringToUTF8(NNBHttp.all[id].error, to, size),

  nnb_http_free__deps: ['$NNBHttp'],
  nnb_http_free__sig: 'vi',
  nnb_http_free: id => {
    const r = NNBHttp.all[id];
    NNBHttp.all[id] = null;
    if (!r.done) r.abort.abort();
  },
});

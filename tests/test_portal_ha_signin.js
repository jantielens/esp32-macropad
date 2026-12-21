const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const storage = new Map();
let now = 1700000000000;
const FakeDate = class extends Date {
    static now() { return now; }
};
const location = {
    origin: 'http://macropad.local',
    pathname: '/',
    href: 'http://macropad.local/'
};
const context = vm.createContext({
    URL,
    Date: FakeDate,
    setTimeout,
    clearTimeout,
    window: {location},
    document: {},
    sessionStorage: {
        getItem(key) { return storage.has(key) ? storage.get(key) : null; },
        setItem(key, value) { storage.set(key, value); },
        removeItem(key) { storage.delete(key); }
    }
});
context.FormData = class {
    constructor() { this.values = []; }
    append(key, value) { this.values.push([key, value]); }
    get(key) {
        const entry = this.values.find(([name]) => name === key);
        return entry && entry[1];
    }
};
context.fetch = async function (url, options) {
    context.lastFetch = {url, options};
    return {
        ok: context.fetchOk !== false,
        async json() {
            return {access_token: 'temporary-access', refresh_token: 'temporary-refresh'};
        }
    };
};

for (const file of ['portal_fragment_init.js']) {
    vm.runInContext(fs.readFileSync('src/app/web/' + file, 'utf8'), context);
}

function expectValidUrl(input, expected) {
    const result = context.normalizeHaUrl(input);
    assert.equal(result.valid, true, input);
    assert.equal(result.value, expected);
}

function expectInvalidUrl(input) {
    assert.equal(context.normalizeHaUrl(input).valid, false, input);
}

expectValidUrl('http://ha.local:8123/', 'http://ha.local:8123');
expectValidUrl('https://example.com/ha/', 'https://example.com/ha');
expectValidUrl('http://x/' + 'a'.repeat(118), 'http://x/' + 'a'.repeat(118));
expectInvalidUrl('http://x/' + 'a'.repeat(119));
expectInvalidUrl('ftp://ha.local');
expectInvalidUrl('http://user:pass@ha.local');
expectInvalidUrl('http://ha.local/?token=value');
expectInvalidUrl('not a URL');
assert.equal(context.normalizeHaUrl('').valid, true);

const firstTokenName = context.haTokenClientName('desk', 'a'.repeat(64));
assert.equal(firstTokenName, 'ESP32 Macropad (desk) 2023-11-14T22-13-20-000Z aaaaaaaaaaaa');
assert.notEqual(context.haTokenClientName('desk', 'b'.repeat(64)), firstTokenName);

const state = 'a'.repeat(64);
const record = {
    state,
    hassUrl: 'http://ha.local:8123',
    clientId: location.origin + '/',
    redirectUrl: context.haOAuthRedirectUrl(),
    createdAt: now
};
storage.set('ha-oauth-' + state, JSON.stringify(record));
assert.equal(context.consumeHaOAuthState(state).hassUrl, record.hassUrl);
assert.equal(storage.has('ha-oauth-' + state), false);
assert.throws(() => context.consumeHaOAuthState(state), /invalid or expired/);

const expiredState = 'b'.repeat(64);
storage.set('ha-oauth-' + expiredState, JSON.stringify({
    ...record,
    state: expiredState,
    createdAt: now - 600001
}));
assert.throws(() => context.consumeHaOAuthState(expiredState), /invalid or expired/);
assert.equal(storage.has('ha-oauth-' + expiredState), false);

const wrongOriginState = 'c'.repeat(64);
storage.set('ha-oauth-' + wrongOriginState, JSON.stringify({
    ...record,
    state: wrongOriginState,
    clientId: 'http://other.local/'
}));
assert.throws(() => context.consumeHaOAuthState(wrongOriginState), /invalid or expired/);

const callbackLocation = new URL('http://macropad.local/?ha_signin=1&code=one-time-code&state=' +
    state + '&keep=this');
location.href = callbackLocation.href;
location.search = callbackLocation.search;
location.hash = callbackLocation.hash;
let cleanedUrl;
const navContext = vm.createContext({
    URL,
    window: {
        location,
        addEventListener() {}
    },
    document: {
        readyState: 'loading',
        getElementById() { return null; },
        addEventListener() {}
    },
    history: {replaceState(_state, _title, url) { cleanedUrl = url; }},
    matchMedia() { return {addEventListener() {}}; }
});
vm.runInContext(fs.readFileSync('src/app/web/portal_nav.js', 'utf8'), navContext);
assert.equal(navContext.window.__haSignInCallback.code, 'one-time-code');
assert.equal(navContext.window.__haSignInCallback.state, state);
assert.equal(cleanedUrl, '/?keep=this');

class FakeWebSocket {
    constructor(url) {
        this.url = url;
        this.listeners = {};
        this.closed = false;
        this.mode = FakeWebSocket.nextMode;
        FakeWebSocket.nextMode = 'success';
        FakeWebSocket.instances.push(this);
        setImmediate(() => this.emit('message', {data: JSON.stringify({type: 'auth_required'})}));
    }
    addEventListener(type, callback) {
        (this.listeners[type] || (this.listeners[type] = [])).push(callback);
    }
    removeEventListener(type, callback) {
        this.listeners[type] = (this.listeners[type] || []).filter((handler) => handler !== callback);
    }
    emit(type, event) {
        (this.listeners[type] || []).slice().forEach((callback) => callback(event));
    }
    send(payload) {
        const message = JSON.parse(payload);
        FakeWebSocket.messages.push(message);
        if (message.type === 'auth') {
            const type = this.mode === 'auth-invalid' ? 'auth_invalid' : 'auth_ok';
            setImmediate(() => this.emit('message', {data: JSON.stringify({type})}));
        } else if (message.type === 'auth/long_lived_access_token') {
            setImmediate(() => this.emit('message', {data: JSON.stringify({
                id: message.id,
                type: 'result',
                success: this.mode !== 'duplicate',
                result: this.mode === 'duplicate' ? undefined : 'created-token',
                error: this.mode === 'duplicate' ? {message: 'Token already exists'} : undefined
            })}));
        }
    }
    close() { this.closed = true; }
}
FakeWebSocket.instances = [];
FakeWebSocket.messages = [];
context.WebSocket = FakeWebSocket;

(async function testHomeAssistantAuthRequests() {
    const auth = await context.haExchangeAuthCode(record, 'one-time-code');
    assert.equal(context.lastFetch.url, record.hassUrl + '/auth/token');
    assert.equal(context.lastFetch.options.method, 'POST');
    assert.equal(context.lastFetch.options.credentials, 'same-origin');
    assert.equal(context.lastFetch.options.body.get('grant_type'), 'authorization_code');
    assert.equal(context.lastFetch.options.body.get('code'), 'one-time-code');
    assert.equal(context.lastFetch.options.body.get('client_id'), record.clientId);
    assert.equal(auth.data.access_token, 'temporary-access');
    assert.equal(auth.data.refresh_token, 'temporary-refresh');
    assert.equal(auth.data.hassUrl, record.hassUrl);

    context.fetchOk = false;
    await assert.rejects(
        context.haExchangeAuthCode(record, 'rejected-code'),
        /Unable to exchange/
    );
    context.fetchOk = true;

    let authenticated = false;
    const token = await context.haRequestLongLivedToken(
        {data: {...auth.data, hassUrl: 'https://ha.example/instance'}},
        'desk',
        state,
        () => { authenticated = true; }
    );
    assert.equal(token, 'created-token');
    assert.equal(authenticated, true);
    assert.equal(FakeWebSocket.instances[0].url, 'wss://ha.example/instance/api/websocket');
    assert.equal(FakeWebSocket.instances[0].closed, true);
    assert.deepEqual(FakeWebSocket.messages[0], {
        type: 'auth',
        access_token: 'temporary-access'
    });
    assert.equal(FakeWebSocket.messages[1].type, 'auth/long_lived_access_token');
    assert.equal(FakeWebSocket.messages[1].client_name.includes(state.slice(0, 12)), true);
    assert.equal(FakeWebSocket.messages[1].lifespan, 3650);

    FakeWebSocket.nextMode = 'duplicate';
    await assert.rejects(
        context.haRequestLongLivedToken(auth, 'desk', state),
        /Token already exists/
    );
    assert.equal(FakeWebSocket.instances[1].closed, true);

    FakeWebSocket.nextMode = 'auth-invalid';
    const sentBeforeInvalidAuth = FakeWebSocket.messages.length;
    await assert.rejects(
        context.haRequestLongLivedToken(auth, 'desk', state),
        /rejected the temporary authorization/
    );
    assert.equal(FakeWebSocket.messages.length, sentBeforeInvalidAuth + 1);
    assert.equal(FakeWebSocket.instances[2].closed, true);

    console.log('portal_ha_signin: PASS');
})().catch((error) => {
    console.error(error);
    process.exitCode = 1;
});

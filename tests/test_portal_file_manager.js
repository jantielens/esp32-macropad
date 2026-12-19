const assert = require('assert');
const fs = require('fs');
const vm = require('vm');

class Element {
    constructor(tag) {
        this.tag = tag;
        this.children = [];
        this.listeners = {};
        this.attributes = {};
        this.classList = { add() {} };
    }
    append(...children) { this.children.push(...children); }
    appendChild(child) { this.append(child); return child; }
    replaceChildren(...children) { this.children = children; }
    set textContent(value) { this.text = String(value); this.children = []; }
    get textContent() { return this.text || this.children.map(child => child.textContent).join(''); }
    setAttribute(name, value) { this.attributes[name] = value; }
    addEventListener(name, callback) { this.listeners[name] = callback; }
    emit(name) { return this.listeners[name]({ preventDefault() {} }); }
    click() { this.clicked = true; if (this.listeners.click) this.emit('click'); }
    focus() {}
    showModal() { this.open = true; }
    close() { this.open = false; if (this.listeners.close) this.emit('close'); }
    querySelectorAll(tag) {
        return this.children.flatMap(child => [
            ...(child.tag === tag ? [child] : []), ...child.querySelectorAll(tag)
        ]);
    }
}

const tick = () => new Promise(resolve => setImmediate(resolve));

async function checkListingContention() {
    let responses = [];
    let calls = [];
    let timers = new Map();
    let nextTimer = 0;
    const context = {
        URLSearchParams, AbortController, DOMException,
        setTimeout(callback, delay) {
            const id = ++nextTimer;
            timers.set(id, { callback, delay });
            return id;
        },
        clearTimeout(id) { timers.delete(id); },
        fetch(url) {
            calls.push(url);
            return Promise.resolve(responses.shift());
        }
    };
    context.window = context;
    vm.runInNewContext(fs.readFileSync('src/app/web/portal_file_manager_client.js', 'utf8'), context);
    const client = context.portalFileManagerClient;
    const response = (status, body) => ({ status, ok: status === 200, json: async () => body });
    const busy = () => response(409, { message: 'File manager is busy', code: 'worker_busy' });
    function runTimer(delay) {
        const timer = [...timers].find(([, value]) => value.delay === delay);
        assert(timer, 'Expected timer: ' + delay);
        timers.delete(timer[0]);
        timer[1].callback();
    }

    responses = [busy(), response(200, { entries: [{ asset_id: 'first' }], next_cursor: 'next' }),
        busy(), response(200, { entries: [{ asset_id: 'second' }], next_cursor: null })];
    const listing = client.listAll('sounds', '/sounds');
    await tick();
    runTimer(250);
    await tick();
    runTimer(250);
    const entries = await listing;
    assert.deepStrictEqual(Array.from(entries, entry => entry.asset_id), ['first', 'second']);
    assert.strictEqual(calls.length, 4);
    assert(calls[3].includes('cursor=next'));
    assert.strictEqual(timers.size, 0);

    let finishImages;
    let workerActive = true;
    calls = [];
    context.fetch = url => {
        calls.push(url);
        if (url.includes('/images/')) {
            return new Promise(resolve => {
                finishImages = () => {
                    workerActive = false;
                    resolve(response(200, { entries: [], next_cursor: null }));
                };
            });
        }
        return Promise.resolve(workerActive ? busy()
            : response(200, { entries: [{ asset_id: 'bell' }], next_cursor: null }));
    };
    const images = client.listAll('images', '/images');
    const sounds = client.listAll('sounds', '/sounds');
    await tick();
    assert.strictEqual(calls.length, 2, 'Editor listings can overlap');
    finishImages();
    await images;
    runTimer(250);
    assert.strictEqual((await sounds)[0].asset_id, 'bell');
    assert.strictEqual(timers.size, 0);

    context.fetch = url => {
        calls.push(url);
        return Promise.resolve(responses.shift());
    };
    calls = [];
    responses = [response(409, { message: 'Other conflict' })];
    await assert.rejects(client.list('sounds', '/sounds'), /Other conflict/);
    assert.strictEqual(calls.length, 1, 'Unrelated conflicts must not be retried');
    assert.strictEqual(timers.size, 0);

    calls = [];
    responses = [busy()];
    const controller = new AbortController();
    const cancelled = client.list('sounds', '/sounds', null, null, null, controller.signal);
    await tick();
    controller.abort();
    await assert.rejects(cancelled, error => error.name === 'AbortError');
    assert.strictEqual(calls.length, 1);
    assert.strictEqual(timers.size, 0, 'Cancellation clears retry and deadline timers');

    responses = [busy()];
    const timedOut = client.list('sounds', '/sounds');
    await tick();
    runTimer(125000);
    await assert.rejects(timedOut, /timed out/);
    assert.strictEqual(timers.size, 0);
}

async function main() {
    const root = new Element('div');
    const events = {};
    const requests = [];
    let cancelUpload, finishUpload, progress, modalCancel, finalizing = false;
    const operations = { upload: true, download: true, delete_file: true, browse_folders: true,
        create_folder: false, delete_folder: false };
    function page(entries, cursor = null) {
        return { entries, next_cursor: cursor, operations, warnings: [], total_entries: 2, total_files: 2 };
    }
    const first = { name: '<one>.png', path: '/images/one.png', type: 'file', size_bytes: 10 };
    const second = { name: 'two.png', path: '/images/two.png', type: 'file', size_bytes: 20 };
    let nextPage = page([first], 'next');
    nextPage.warnings = ['Some entries could not be addressed.'];
    let delayed;
    const client = {
        capabilities: async () => ({
            root: '/images', operations, accepted_extensions: ['.png'], max_upload_bytes: null,
            naming: { mode: 'filename', required_extension: '', pattern: '', max_name_bytes: 191 }
        }),
        list(provider, path, sort, order, cursor, signal) {
            requests.push({ provider, path, sort, order, cursor, signal });
            return delayed || Promise.resolve(nextPage);
        },
        readUrl: (provider, path, download) => path + (download ? '?download=1' : ''),
        upload(provider, path, file, onProgress) {
            assert.strictEqual(path, '/images/upload.png');
            progress = onProgress;
            return {
                promise: new Promise((resolve, reject) => {
                    finishUpload = resolve;
                    cancelUpload = () => reject(new Error('Upload cancelled'));
                }),
                cancel() { cancelUpload(); }
            };
        }
    };
    const context = {
        AbortController, console,
        document: {
            createElement: tag => new Element(tag),
            createTextNode(text) { const node = new Element('#text'); node.textContent = text; return node; }
        },
        window: {
            portalFileManagerClient: client,
            addEventListener(name, callback) { events[name] = callback; },
            removeEventListener(name) { delete events[name]; }
        },
        portalOperation: {
            async run(options, callback) {
                modalCancel = options.cancel;
                try { await callback({ stage() {}, finalizing() { finalizing = true; } }); }
                catch (error) { assert.match(error.message, /cancelled/); }
            }
        }
    };
    vm.runInNewContext(fs.readFileSync('src/app/web/portal_file_manager_ui.js', 'utf8'), context);
    const manager = context.window.portalFileManagerMount(root, 'images');
    await tick();
    const body = root.querySelectorAll('tbody')[0];
    const more = root.querySelectorAll('button').find(button => button.textContent === 'Load more');
    assert.strictEqual(root.children[0].textContent, 'Some entries could not be addressed.');
    assert.strictEqual(root.querySelectorAll('nav')[0].hidden, false);
    assert.strictEqual(body.children.length, 1);
    assert.strictEqual(body.children[0].children[0].textContent, first.name);
    assert.strictEqual(root.querySelectorAll('button').find(button => button.title === 'Upload').hidden, false);
    assert.strictEqual(root.querySelectorAll('button').find(button => button.title === 'New folder').hidden, true);
    const links = root.querySelectorAll('a');
    assert(links.some(link => link.href === '/images/one.png?download=1'));
    nextPage = page([second]);
    more.emit('click');
    await tick();
    assert.strictEqual(requests[1].cursor, 'next');
    assert.strictEqual(body.children.length, 2);
    assert.strictEqual(more.hidden, true);
    const sort = root.querySelectorAll('select')[0];
    sort.value = 'modified';
    nextPage = page([second]);
    sort.emit('change');
    await tick();
    assert.strictEqual(requests[2].cursor, null);
    assert.strictEqual(requests[2].sort, 'modified');
    assert.strictEqual(body.children.length, 1);

    const input = root.querySelectorAll('input')[0];
    root.querySelectorAll('button').find(button => button.title === 'Upload').emit('click');
    assert.strictEqual(input.clicked, true);
    input.files = [{ name: 'upload.png', size: 10 }];
    input.emit('change');
    progress(10, 10, true);
    assert.strictEqual(finalizing, true);
    modalCancel();
    await tick();
    assert(root.textContent.includes('Upload cancelled'));
    assert.strictEqual(input.disabled, false);

    input.files = [{ name: 'upload.png', size: 10 }];
    input.emit('change');
    finishUpload({ success: true, warning: 'Reload unavailable' });
    await tick();
    assert(root.textContent.includes('Reload unavailable'));
    assert.strictEqual(input.disabled, false);

    let completeRead;
    delayed = new Promise(resolve => { completeRead = resolve; });
    const pending = manager.refresh();
    const before = body.textContent;
    events['portal-fragment-leave']();
    assert.strictEqual(requests[requests.length - 1].signal.aborted, true);
    completeRead(page([first]));
    await pending;
    assert.strictEqual(body.textContent, before);
    assert.strictEqual(events['portal-fragment-leave'], undefined);

    client.capabilities = async () => ({
        root: '/sounds', operations: { ...operations, play: true }, accepted_extensions: ['.mp3'],
        max_upload_bytes: 524288,
        naming: { mode: 'asset_id', required_extension: '.mp3', pattern: '^[a-zA-Z0-9_-]{1,31}$', max_name_bytes: 31 }
    });
    nextPage = page([{ name: 'Bell.mp3', path: '/sounds/Bell.mp3', type: 'file', asset_id: 'Bell' }]);
    nextPage.operations = { ...operations, play: true };
    delayed = null;
    let played;
    client.play = async id => { played = id; };
    let soundUploads = 0;
    client.upload = (provider, path) => {
        soundUploads++;
        assert.strictEqual(provider, 'sounds');
        assert.strictEqual(path, '/sounds/New-Bell.mp3');
        return { promise: Promise.resolve({ success: true }) };
    };
    const soundRoot = new Element('div');
    const sounds = context.window.portalFileManagerMount(soundRoot, 'sounds');
    await tick();
    const soundInputs = soundRoot.querySelectorAll('input');
    const soundDialog = soundRoot.querySelectorAll('dialog')[0];
    const soundForm = soundRoot.querySelectorAll('form')[0];
    soundInputs[0].files = [{ name: 'New Bell.mp3', size: 10 }];
    soundInputs[0].emit('change');
    assert.strictEqual(soundInputs[1].value, 'New-Bell');
    assert.strictEqual(soundDialog.open, true);
    assert.strictEqual(soundUploads, 0);
    soundRoot.querySelectorAll('button').find(button => button.title === 'Play on device').emit('click');
    await tick();
    assert.strictEqual(played, 'Bell');
    soundForm.emit('submit');
    await tick();
    assert.strictEqual(soundUploads, 1);
    assert.strictEqual(soundDialog.open, false);
    assert(soundRoot.textContent.includes('File uploaded.'));
    sounds.dispose();

    client.capabilities = async () => ({
        root: '/fonts', operations: { ...operations, browse_folders: false }, accepted_extensions: ['.ttf'], max_upload_bytes: null,
        naming: { mode: 'asset_id', required_extension: '.ttf', pattern: '^[a-z0-9_-]{1,31}$', max_name_bytes: 31 }
    });
    const fontRoot = new Element('div');
    const fonts = context.window.portalFileManagerMount(fontRoot, 'fonts');
    await tick();
    assert.strictEqual(fontRoot.querySelectorAll('nav')[0].hidden, true);
    assert(!fontRoot.querySelectorAll('th').some(header => header.textContent === 'Type'));
    const fontInputs = fontRoot.querySelectorAll('input');
    fontInputs[0].files = [{ name: 'My Font.ttf', size: 10 }];
    fontInputs[0].emit('change');
    assert.strictEqual(fontInputs[1].value, 'my-font');
    fontInputs[1].value = 'Bad';
    fontRoot.querySelectorAll('form')[0].emit('submit');
    assert(fontRoot.textContent.includes('Enter a valid asset ID'));
    assert.strictEqual(fontRoot.querySelectorAll('dialog')[0].open, true);
    fontRoot.querySelectorAll('button').find(button => button.textContent === 'Cancel').emit('click');
    assert.strictEqual(fontRoot.querySelectorAll('dialog')[0].open, false);
    assert.strictEqual(soundUploads, 1);
    fonts.dispose();

    client.capabilities = async () => ({
        root: '/', operations, accepted_extensions: [], max_upload_bytes: null,
        naming: { mode: 'filename', required_extension: '', pattern: '', max_name_bytes: 191 }
    });
    client.list = async (provider, path) => path === '/'
        ? { ...page([{ name: 'config', path: '/config', type: 'directory' }]),
            warnings: ['Raw Storage is unmanaged.'], total_entries: 1, total_files: 0 }
        : { ...page([
            { name: 'sub', path: '/config/sub', type: 'directory' },
            { name: 'settings.json', path: '/config/settings.json', type: 'file' }
        ]), total_entries: 2, total_files: 1 };
    const storageRoot = new Element('div');
    const storage = context.window.portalFileManagerMount(storageRoot, 'storage');
    await tick();
    assert.strictEqual(storageRoot.children[0].textContent, 'Raw Storage is unmanaged.');
    assert.strictEqual(storageRoot.querySelectorAll('nav')[0].textContent, 'Location:Root');
    assert(storageRoot.textContent.includes('Showing 1 of 1 item.'));
    assert(!storageRoot.textContent.includes('0 files in this folder'));
    assert(!storageRoot.querySelectorAll('th').some(header => header.textContent === 'Type'));
    const configFolder = storageRoot.querySelectorAll('button')
        .find(button => button.attributes['aria-label'] === 'Open folder config');
    assert(configFolder.children.some(child => child.textContent === 'Folder'));
    configFolder.emit('click');
    await tick();
    const breadcrumb = storageRoot.querySelectorAll('nav')[0];
    assert(storageRoot.textContent.includes('Showing 2 of 2 items · 1 file in this folder.'));
    breadcrumb.querySelectorAll('button').find(button => button.textContent === 'Root').emit('click');
    await tick();
    assert.strictEqual(storageRoot.querySelectorAll('nav')[0].textContent, 'Location:Root');
    storage.dispose();

    client.list = async () => ({ ...page([]),
        warnings: ['Some entries could not be addressed.'] });
    const musicRoot = new Element('div');
    const music = context.window.portalFileManagerMount(musicRoot, 'music');
    await tick();
    assert.strictEqual(musicRoot.children[0].textContent, 'Some entries could not be addressed.');
    music.dispose();
    await checkListingContention();
    console.log('portal_file_manager: PASS');
}
main().catch(error => { console.error(error); process.exitCode = 1; });

const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

class Element {
    constructor(id) {
        this.id = id;
        this.options = [];
        this.value = '';
        this.textContent = '';
        this.className = '';
        this.listeners = {};
        this.download = '';
    }
    addEventListener(type, handler) { (this.listeners[type] ||= []).push(handler); }
    dispatch(type) { (this.listeners[type] || []).forEach(handler => handler({ type })); }
    appendChild(option) { this.options.push(option); }
    replaceChildren() { this.options = []; this.value = ''; }
    click() { if (this.id === 'templates-save') this.dispatch('click'); }
}

function response(status, payload, raw) {
    return {
        ok: status >= 200 && status < 300,
        status,
        async json() { return payload; },
        async text() { return raw === undefined ? JSON.stringify(payload) : raw; }
    };
}

async function testCatalogEditor() {
    const elements = new Map();
    const calls = [];
    const downloads = [];
    const messages = [];
    let loadResult;
    let postResult = response(200, { success: true, generation: 2 });
    const catalog = { schema: 2, templates: [{ id: 'health', name: 'Health' }] };
    const input = new Element('templates-json');
    input.value = 'draft before read';
    const context = {
        document: {
            getElementById(id) {
                if (!elements.has(id)) elements.set(id, id === 'templates-json' ? input : new Element(id));
                return elements.get(id);
            },
            createElement() {
                const link = new Element('download-link');
                link.click = () => downloads.push({ href: link.href, name: link.download });
                return link;
            }
        },
        window: {
            async padTemplateCatalogLoad() { return loadResult; },
            padTemplateCatalogSet(value) { context.catalogSet = value; }
        },
        TextEncoder,
        Blob: class { constructor(parts) { this.text = parts.join(''); } },
        URL: {
            createObjectURL(blob) { context.downloadedText = blob.text; return 'blob:saved'; },
            revokeObjectURL() {}
        },
        async fetch(url, options = {}) {
            calls.push({ url, options });
            if (options.method === 'POST') return postResult;
            return response(200, catalog, JSON.stringify(catalog));
        },
        showMessage(message, kind) { messages.push({ message, kind }); }
    };
    vm.createContext(context);
    vm.runInContext(fs.readFileSync('src/app/web/portal_templates.js', 'utf8'), context);

    let resolveLoad;
    loadResult = new Promise(resolve => { resolveLoad = resolve; });
    const init = context.window.init_templates_fragment();
    input.value = 'user edited while loading';
    input.dispatch('input');
    resolveLoad(catalog);
    await init;
    assert.equal(input.value, 'user edited while loading', 'late catalog reads must preserve drafts');

    const maxBytes = 131072;
    const boundaryCatalog = { schema: 2, templates: [], note: 'é'.repeat(100) + ' spaces  inside ' };
    const initialBytes = new TextEncoder().encode(JSON.stringify(boundaryCatalog)).length;
    boundaryCatalog.note += 'x'.repeat(maxBytes - initialBytes);
    input.value = JSON.stringify(boundaryCatalog, null, 2);
    input.dispatch('input');
    assert.ok(new TextEncoder().encode(input.value).length > maxBytes,
        'editor formatting must not count against the upload limit');
    postResult = response(200, { success: true, generation: 3 });
    elements.get('templates-save').dispatch('click');
    await new Promise(resolve => setImmediate(resolve));
    const uploaded = calls.find(call => call.options.method === 'POST').options.body;
    assert.equal(new TextEncoder().encode(uploaded).length, maxBytes);
    assert.equal(uploaded, JSON.stringify(boundaryCatalog),
        'the counted compact JSON must be the exact upload, preserving string whitespace and Unicode');
    assert.equal(input.value, JSON.stringify(boundaryCatalog, null, 2), 'saving must keep the readable draft');
    assert.equal(elements.get('templates-byte-count').textContent, 'Upload size: 131,072 / 131,072 bytes');

    boundaryCatalog.note += 'é';
    input.value = JSON.stringify(boundaryCatalog);
    input.dispatch('input');
    const countBefore = calls.filter(call => call.options.method === 'POST').length;
    elements.get('templates-save').dispatch('click');
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(calls.filter(call => call.options.method === 'POST').length, countBefore,
        'UTF-8 byte limit must reject oversized drafts');
    assert.match(elements.get('templates-byte-count').textContent, /131,074 \/ 131,072 bytes\. 2 bytes over/);
    assert.match(elements.get('templates-byte-count').className, /text-danger/);
    assert.match(elements.get('templates-status').textContent, /2 bytes over the 128 KiB upload limit/);

    input.value = '{"templates":[';
    input.dispatch('input');
    assert.match(elements.get('templates-syntax').textContent, /^Invalid JSON:/);
    assert.match(elements.get('templates-node-count').textContent, /unavailable/);
    assert.match(elements.get('templates-byte-count').textContent, /unavailable/);
    assert.equal(elements.get('templates-node-breakdown').hidden, true);
    elements.get('templates-save').dispatch('click');
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(calls.filter(call => call.options.method === 'POST').length, countBefore);

    input.value = JSON.stringify({ schema: 2, templates: [
        { id: 'list', view: { type: 'column', children: [
            { type: 'label', text: 'Header' },
            { type: 'repeat', as: 'metric', item: { type: 'row', children: [
                { type: 'label', text: 'Item' }
            ] } }
        ] } },
        { id: 'overlay', view: { type: 'overlay', children: [{ type: 'box' }] } }
    ] });
    input.dispatch('input');
    assert.equal(elements.get('templates-syntax').textContent, 'JSON: Valid. Schema: 2.');
    assert.equal(elements.get('templates-node-count').textContent, 'Authored nodes: 7 / 512');
    const viewRows = () => elements.get('templates-node-details').options.map(row =>
        row.options.map(cell => cell.textContent));
    assert.deepEqual(viewRows(), [['list', 'base', '5 / 64'], ['overlay', 'base', '2 / 64']]);
    assert.equal(elements.get('templates-node-breakdown').hidden, false);
    assert.doesNotMatch(elements.get('templates-byte-count').className, /text-danger/);
    const makeView = count => {
        const view = { type: 'column', children: [] };
        let remaining = count - 1;
        while (remaining > 0) {
            if (remaining === 1) {
                view.children.push({ type: 'label', text: 'Item' });
                --remaining;
                continue;
            }
            const childCount = Math.min(15, remaining - 1);
            view.children.push({
                type: 'column',
                children: Array.from({ length: childCount }, () => ({ type: 'label', text: 'Item' }))
            });
            remaining -= childCount + 1;
        }
        return view;
    };
    input.value = JSON.stringify({ schema: 2, templates: [
        { id: 'views', view: makeView(64), variants: [{ min_width: 1, view: makeView(64) }] }
    ] });
    input.dispatch('input');
    assert.equal(elements.get('templates-node-count').textContent, 'Authored nodes: 128 / 512');
    assert.deepEqual(viewRows(), [['views', 'base', '64 / 64'], ['views', 'variant 1', '64 / 64']]);
    input.value = JSON.stringify({ schema: 2, templates: [
        { id: 'over', view: makeView(65), variants: [{ min_width: 1, view: makeView(65) }] }
    ] });
    input.dispatch('input');
    assert.match(elements.get('templates-node-count').textContent,
        /130 \/ 512\. A view exceeds the 64-node limit/);
    assert.deepEqual(viewRows(), [['over', 'base', '65 / 64'], ['over', 'variant 1', '65 / 64']]);
    assert.match(elements.get('templates-node-count').className, /text-danger/);
    input.value = JSON.stringify({ schema: 2, templates: Array.from({ length: 8 }, (_, index) =>
        ({ id: 'template_' + index, view: makeView(64) })) });
    input.dispatch('input');
    assert.equal(elements.get('templates-node-count').textContent, 'Authored nodes: 512 / 512');
    assert.doesNotMatch(elements.get('templates-node-count').className, /text-danger/);
    const overLimit = JSON.parse(input.value);
    overLimit.templates[7].view = makeView(63);
    overLimit.templates.push({ id: 'extra', view: makeView(2) });
    input.value = JSON.stringify(overLimit);
    input.dispatch('input');
    assert.match(elements.get('templates-node-count').textContent, /513 \/ 512\. Catalog node limit exceeded/);
    input.value = JSON.stringify({ schema: 1, templates: [] });
    input.dispatch('input');
    assert.match(elements.get('templates-syntax').textContent, /Schema 2 is required/);
    assert.match(elements.get('templates-syntax').className, /text-danger/);
    assert.doesNotMatch(elements.get('templates-node-count').className, /text-danger/);
    input.value = 'null';
    input.dispatch('input');
    assert.match(elements.get('templates-syntax').textContent, /Schema 2 is required/);
    input.value = JSON.stringify({ templates: [{ id: 'bad', view: { type: 'row', children: {} } }] });
    input.dispatch('input');
    assert.match(elements.get('templates-node-count').textContent, /unavailable/);
    assert.equal(elements.get('templates-node-breakdown').hidden, true);
    assert.deepEqual(viewRows(), [], 'invalid views must clear stale details');

    input.value = JSON.stringify(catalog);
    postResult = response(400, {
        success: false, message: 'Unknown item field', code: 'invalid_item_field',
        path: '$.templates[0].view.children[0].item.children[0].text'
    });
    elements.get('templates-save').dispatch('click');
    await new Promise(resolve => setImmediate(resolve));
    assert.match(elements.get('templates-status').textContent, /invalid_item_field/);
    assert.match(elements.get('templates-status').textContent, /item\.children/);

    postResult = response(200, {
        success: true, generation: 4,
        warning: { code: 'backup_cleanup_pending', message: 'Catalog saved; backup cleanup is pending' }
    });
    elements.get('templates-save').dispatch('click');
    await new Promise(resolve => setImmediate(resolve));
    assert.match(elements.get('templates-status').textContent, /^Catalog saved\./);
    assert.equal(messages.at(-1).kind, 'success', 'committed cleanup warning must not be a retry failure');
    assert.equal(context.catalogSet.schema, 2);

    input.value = 'unsaved draft';
    elements.get('templates-download').dispatch('click');
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(context.downloadedText, JSON.stringify(catalog));
    assert.equal(downloads[0].name, 'templates.json');
    assert.notEqual(context.downloadedText, input.value);
}

async function testWidgetSelector() {
    const elements = new Map();
    let fetchResult;
    class Select extends Element {
        set value(value) {
            this._value = this.options.some(option => option.value === value) ? value : '';
        }
        get value() { return this._value || ''; }
    }
    const context = {
        document: {
            getElementById(id) {
                if (!elements.has(id)) elements.set(id, id === 'pad-edit-template-id' ? new Select(id) : new Element(id));
                return elements.get(id);
            },
            createElement() { return new Element('option'); },
            querySelector() { return null; }
        },
        window: {},
        fetch: async () => fetchResult,
        console
    };
    vm.createContext(context);
    vm.runInContext(fs.readFileSync('src/app/web/portal_widget_editor.js', 'utf8'), context);
    vm.runInContext(fs.readFileSync('src/app/web/portal_widget_template.js', 'utf8'), context);
    const editor = context.padWidgetEditor('template');
    editor.load({ widget_template_id: 'removed_id' });
    const select = elements.get('pad-edit-template-id');
    assert.equal(select.value, 'removed_id');
    assert.equal(select.options.find(option => option.value === 'removed_id').textContent, 'Missing: removed_id');
    const built = {};
    context.padWidgetEditorBuild(built, editor);
    assert.equal(built.widget_template_id, 'removed_id', 'missing IDs must round-trip unchanged');

    fetchResult = Promise.reject(new Error('offline'));
    editor.init();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(select.value, 'removed_id', 'failed reads must retain the current selection');
    assert.match(elements.get('pad-edit-template-status').textContent, /Existing selection was kept/);

    fetchResult = Promise.resolve(response(200, { schema: 2, templates: [{ id: 'saved', name: 'Saved' }] }));
    await context.window.padTemplateCatalogLoad(true);
    assert.equal(select.value, 'removed_id');
    assert.equal(select.options.find(option => option.value === 'saved').textContent, 'Saved (saved)');
}

(async () => {
    await testCatalogEditor();
    await testWidgetSelector();
    console.log('PASS: Template catalog authoring and widget selector');
})().catch(error => {
    console.error(error);
    process.exitCode = 1;
});

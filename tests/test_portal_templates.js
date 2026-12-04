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

    input.value = '"' + 'x'.repeat(32766) + '"';
    input.dispatch('input');
    postResult = response(200, { success: true, generation: 3 });
    elements.get('templates-save').dispatch('click');
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(calls.find(call => call.options.method === 'POST').options.body.length, 32768);

    input.value = 'é'.repeat(16385);
    input.dispatch('input');
    const countBefore = calls.filter(call => call.options.method === 'POST').length;
    elements.get('templates-save').dispatch('click');
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(calls.filter(call => call.options.method === 'POST').length, countBefore,
        'UTF-8 byte limit must reject oversized drafts');
    assert.match(elements.get('templates-byte-count').textContent, /^32770 \/ 32768 bytes$/);

    input.value = '{"templates":[';
    input.dispatch('input');
    assert.match(elements.get('templates-syntax').textContent, /^Invalid JSON:/);
    assert.match(elements.get('templates-node-count').textContent, /unavailable/);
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
    assert.match(elements.get('templates-syntax').textContent, /^JSON syntax valid/);
    assert.match(elements.get('templates-node-count').textContent,
        /7 \/ 256 total; per-view: list base: 5 \/ 64; overlay base: 2 \/ 64/);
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
    assert.match(elements.get('templates-node-count').textContent,
        /128 \/ 256 total; per-view: views base: 64 \/ 64; views variant 1: 64 \/ 64/);
    input.value = JSON.stringify({ schema: 2, templates: [
        { id: 'over', view: makeView(65), variants: [{ min_width: 1, view: makeView(65) }] }
    ] });
    input.dispatch('input');
    assert.match(elements.get('templates-node-count').textContent,
        /130 \/ 256 total; per-view: over base: 65 \/ 64; over variant 1: 65 \/ 64/);
    assert.match(elements.get('templates-node-count').textContent, /Draft feedback only/);
    input.value = JSON.stringify({ schema: 1, templates: [] });
    input.dispatch('input');
    assert.match(elements.get('templates-syntax').textContent, /schema must be 2/);
    input.value = JSON.stringify({ templates: [{ id: 'bad', view: { type: 'row', children: {} } }] });
    input.dispatch('input');
    assert.match(elements.get('templates-node-count').textContent, /unavailable/);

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

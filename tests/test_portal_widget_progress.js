const assert = require('assert');
const fs = require('fs');
const vm = require('vm');

class Element {
    constructor(id) {
        this.id = id; this.value = ''; this.checked = false; this.listeners = {};
        this.dataset = {}; this.style = { setProperty(name, value) { this[name] = value; } }; this.textContent = id;
        this.tagName = /(?:layout|shape|inactive-style|partial|order|origin|direction|effect|preset)$/.test(id) ? 'SELECT' : 'INPUT';
        this.swatch = { title: '' };
    }
    addEventListener(type, callback) { (this.listeners[type] ||= []).push(callback); }
    dispatchEvent(event) { (this.listeners[event.type] || []).forEach(callback => callback(event)); }
    setAttribute() {}
    appendChild(child) { elements.set(child.id, child); }
    closest() { return this; }
    querySelector(selector) { return selector === '.bc-swatch' ? this.swatch : null; }
}
const elements = new Map();
const document = {
    getElementById(id) {
        if (!elements.has(id)) elements.set(id, new Element(id));
        return elements.get(id);
    },
    querySelector(selector) {
        const match = /label\[for="([^"]+)"\]/.exec(selector);
        return match ? this.getElementById(match[1] + '-label') : null;
    },
    createElement() { return new Element(''); }
};
let confirmed = false;
let picker;
let workspaceEdits = 0;
const context = vm.createContext({
    document, TextEncoder, confirm: () => confirmed,
    PAD_FIRMWARE_DEFAULTS: { widget_series_color_2: '#2196F3', widget_series_color_3: '#9C27B0', widget_series_color_4: '#FF9800',
        widget_reference_color: '#888888' },
    Event: class { constructor(type) { this.type = type; } preventDefault() {} },
    padInitBindableColor() {}, padRefreshBindableColor() {},
    padOpenIconPicker: options => { picker = options; },
    padWorkspaceEdit: () => { workspaceEdits++; },
    padPruneDraftIconSources() {},
    padGetEffectiveDefault: () => '#ffffff',
    padColorNormalizeLiteral: value => /^#[0-9a-f]{6}$/i.test(value) ? value : null,
    padColorValue: value => value || '',
    namedColorPreview: value => value,
    padGetBindableColor: id => document.getElementById(id).value.trim(),
    padSetBindableColor(id, value, fallback) {
        const el = document.getElementById(id);
        el.value = value || fallback || '';
        el.dispatchEvent(new context.Event('input'));
    }
});
vm.runInContext(fs.readFileSync('src/app/web/portal_widget_editor.js', 'utf8'), context);
vm.runInContext(fs.readFileSync('src/app/web/portal_widget_progress.js', 'utf8'), context);
const editor = context.padWidgetEditor('progress');
editor.groups = [];
editor.init();
const get = name => document.getElementById('pad-edit-progress-' + name);
const material = { source_id: 's_0123456789abcdef01234567', kind: 'mono', catalog_id: 'material-symbols:favorite' };
context.padWidgetEditorsLoad({ widget_type: 'progress', widget_progress_icon_3: material });
assert.deepStrictEqual(JSON.parse(JSON.stringify(editor.icons.draft())), [material]);
let iconDraft = {};
context.padWidgetEditorBuild(iconDraft, editor);
assert.deepStrictEqual(JSON.parse(JSON.stringify(iconDraft.widget_progress_icon_3)), material);
assert.strictEqual(iconDraft.widget_progress_icon, undefined);
get('icon-choose-2').dispatchEvent(new context.Event('click'));
assert.strictEqual(picker.monoOnly, true);
picker.onSelect(material);
iconDraft = {};
context.padWidgetEditorBuild(iconDraft, editor);
assert.strictEqual(iconDraft.widget_progress_icon_2.catalog_id, material.catalog_id);
get('icon-remove-3').dispatchEvent(new context.Event('click'));
assert.strictEqual(workspaceEdits, 1);
context.padWidgetEditorBuild(iconDraft, editor);
assert.strictEqual(iconDraft.widget_progress_icon_3, undefined);
picker.onSelect({ kind: 'color', catalog_id: 'noto:red-heart' });
assert.throws(() => context.padWidgetEditorBuild({}, editor), /Choose a Material icon/);
editor.dispose();
assert.strictEqual(editor.icons.draft().length, 0);
context.padWidgetEditorsLoad({ widget_type: 'progress' });
get('icon').value = JSON.stringify(material);
editor.refresh();
assert.strictEqual(get('icon-name').textContent, material.catalog_id);
assert.strictEqual(get('icon-remove').disabled, false);
assert.strictEqual(workspaceEdits, 1, 'Refreshing a restored draft must not mark it edited');
get('icon').value = '';
editor.refresh();
assert.strictEqual(get('icon-name').textContent, 'Use shared Circle/Block shape');
assert.strictEqual(get('icon-remove').disabled, true);
assert.strictEqual(get('units').value, 'auto');
assert.strictEqual(get('auto-fit').checked, true);
assert.strictEqual(get('auto-fit').disabled, true);
let automaticDraft = {};
context.padWidgetEditorBuild(automaticDraft, editor);
assert.strictEqual(automaticDraft.widget_progress_units, 'auto');
assert.strictEqual(automaticDraft.widget_progress_auto_fit, true);
get('units').value = '25';
get('units').dispatchEvent(new context.Event('input'));
assert.strictEqual(get('auto-fit').disabled, false);
assert.strictEqual(get('auto-fit').checked, true);
automaticDraft = {};
context.padWidgetEditorBuild(automaticDraft, editor);
assert.strictEqual(automaticDraft.widget_progress_units, '25');
assert.strictEqual(automaticDraft.widget_progress_auto_fit, true);
get('auto-fit').checked = false;
get('auto-fit').dispatchEvent(new context.Event('change'));
automaticDraft = {};
context.padWidgetEditorBuild(automaticDraft, editor);
assert.strictEqual(automaticDraft.widget_progress_auto_fit, false);
context.padWidgetEditorsLoad({ ...automaticDraft, widget_type: 'progress' });
assert.strictEqual(get('auto-fit').checked, false);
get('units-reset').dispatchEvent(new context.Event('click'));
assert.strictEqual(get('units').value, 'auto');
assert.strictEqual(get('auto-fit').checked, true);
assert.strictEqual(get('auto-fit').disabled, true);
context.padWidgetEditorsLoad({
    widget_type: 'progress', widget_progress_units: 'AUTO', widget_progress_auto_fit: false,
    widget_progress_min: -60, widget_progress_max: 60,
    widget_progress_order: 'columns', widget_progress_columns: 5
});
assert.strictEqual(get('auto-fit').checked, true);
assert.throws(() => context.padWidgetEditorBuild({}, editor), /even columns/);
get('columns').value = '6';
automaticDraft = {};
context.padWidgetEditorBuild(automaticDraft, editor);
assert.strictEqual(automaticDraft.widget_progress_units, 'auto');
assert.strictEqual(automaticDraft.widget_progress_auto_fit, true);
const saved = {
    widget_type: 'progress', widget_data_binding: '[ha:sensor.work_progress]',
    widget_progress_min: '2', widget_progress_max: '100',
    widget_progress_units: '[pad:count]', widget_progress_invert: true,
    widget_progress_gap_x: 3, widget_progress_gap_y: 7,
    widget_progress_active_color: 'auto',
    widget_progress_inactive_style: 'hidden', widget_progress_inactive_color: '[pad:color]',
    widget_progress_seed: 0
};
context.padWidgetEditorsLoad(saved);
assert.strictEqual(get('auto-fit').checked, false);
assert.strictEqual(get('auto-fit').disabled, false);
assert.strictEqual(get('gaps-linked').checked, false);
let draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_match_spacing, false);
assert.strictEqual(draft.widget_progress_gap_x, 3);
assert.strictEqual(draft.widget_progress_gap_y, 7);
assert.strictEqual(draft.widget_progress_inactive_color, '[pad:color]');
assert.strictEqual(draft.widget_progress_active_color, undefined);
assert.strictEqual(get('active-color').value, '');
assert.strictEqual(draft.widget_progress_seed, 0);
context.padWidgetEditorsLoad({ widget_type: 'progress' });
assert.strictEqual(get('gaps-linked').checked, false);
assert.strictEqual(get('gap-y-wrap').hidden, false);
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_match_spacing, false);
assert.strictEqual(draft.widget_progress_gap_x, 'auto');
assert.strictEqual(draft.widget_progress_gap_y, 'auto');
context.padWidgetEditorsLoad({ ...draft, widget_type: 'progress' });
assert.strictEqual(get('gaps-linked').checked, false);
get('gaps-linked').checked = true;
get('gaps-linked').dispatchEvent(new context.Event('change'));
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_match_spacing, true);
context.padWidgetEditorsLoad({ ...draft, widget_type: 'progress' });
assert.strictEqual(get('gaps-linked').checked, true);
context.padWidgetEditorsLoad(saved);
get('preset').value = 'soft_waffle';
get('preset').dispatchEvent(new context.Event('change'));
assert.strictEqual(get('shape').value, 'circle');
assert.strictEqual(get('preset').value, '');
assert.strictEqual(get('inactive-color').value, '[pad:color]');
confirmed = true;
let edits = 0;
get('stagger').addEventListener('input', () => edits++);
get('preset').value = 'soft_waffle';
get('preset').dispatchEvent(new context.Event('change'));
assert.strictEqual(edits, 1);
assert.strictEqual(get('preset').value, '');
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_shape, 'block');
assert.strictEqual(draft.widget_progress_units, '[pad:count]');
assert.strictEqual(draft.widget_progress_invert, true);
assert.strictEqual(draft.widget_data_binding, '[ha:sensor.work_progress]');
assert.strictEqual(draft.widget_progress_min, '2');
assert.strictEqual(draft.widget_progress_max, '100');
assert.strictEqual(draft.widget_progress_inactive_color, undefined);
context.padWidgetEditorsLoad({ ...saved, ...draft, widget_type: 'progress' });
assert.strictEqual(get('shape').value, 'block');
get('columns-reset').dispatchEvent(new context.Event('click'));
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_columns, 'auto');
assert.strictEqual(draft.widget_progress_shape, 'block');
assert.strictEqual(draft.widget_progress_gap_x, 2);
get('gap-x').value = '6';
get('gap-x').dispatchEvent(new context.Event('input'));
assert.strictEqual(get('gap-y').value, '6');
get('gap-x-reset').dispatchEvent(new context.Event('click'));
assert.strictEqual(get('gap-x').value, 'auto');
assert.strictEqual(get('gap-y').value, 'auto');
get('gaps-linked').checked = false;
get('gap-y').value = '7';
get('gap-x').value = '5';
get('gap-x-reset').dispatchEvent(new context.Event('click'));
assert.strictEqual(get('gap-y').value, '7');
get('inactive-color').value = '[pad:color]';
get('inactive-color').dispatchEvent(new context.Event('input'));
assert.strictEqual(get('inactive-color-reset').style.display, 'inline');
get('inactive-color-reset').dispatchEvent(new context.Event('click'));
assert.strictEqual(get('inactive-color').value, '');
assert.strictEqual(get('inactive-color-reset').style.display, 'none');
context.padWidgetEditorBuild({}, editor);
const seed = get('seed').value;
get('reshuffle').dispatchEvent(new context.Event('click'));
assert.notStrictEqual(get('seed').value, seed);
get('units').value = '12junk';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /finite number/);
context.padWidgetEditorsLoad({
    widget_type: 'progress', widget_progress_layout: 'horizontal',
    widget_progress_shape: 'circle', widget_progress_thickness: 19
});
assert.strictEqual(get('thickness-wrap').hidden, true);
get('shape').value = 'block';
get('shape').dispatchEvent(new context.Event('change'));
assert.strictEqual(get('thickness-wrap').hidden, false);
assert.strictEqual(get('thickness').value, '19');
get('shape').value = 'circle';
get('shape').dispatchEvent(new context.Event('change'));
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_thickness, 19);

const stacked = {
    widget_type: 'progress', widget_data_binding: '0.14', widget_data_binding_2: '0.26',
    widget_progress_max: '3', widget_progress_units: '60',
    widget_progress_active_color: '#FF9800', widget_progress_active_color_2: '#F44336',
    widget_data_binding_4: '[pad:other]', widget_progress_active_color_4: '[pad:color]'
};
context.padWidgetEditorsLoad(stacked);
draft = {};
context.padWidgetEditorBuild(draft, editor);
for (const key of Object.keys(stacked).filter(key => key !== 'widget_type'))
    assert.strictEqual(draft[key], stacked[key]);
assert.strictEqual(get('source-1').style['--pad-source-color'], '#FF9800');
assert.strictEqual(get('source-2').style['--pad-source-color'], '#F44336');
get('active-color-2-reset').dispatchEvent(new context.Event('click'));
assert.strictEqual(get('active-color-2').value, '#2196F3');
assert.strictEqual(get('source-2').style['--pad-source-color'], '#2196F3');
get('current-2').value = '-0.26';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /nonnegative/);
get('current-2').value = '[pad:grid_import]';
get('min').value = '1';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /minimum zero/);
get('min').value = '0';
get('invert').checked = true;
assert.throws(() => context.padWidgetEditorBuild({}, editor), /cannot be inverted/);
get('invert').checked = false;
context.padWidgetEditorBuild({}, editor);
get('current-4-reset').dispatchEvent(new context.Event('click'));
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_data_binding_4, undefined);
context.padWidgetEditorsLoad({
    widget_type: 'progress', widget_progress_inactive_style: 'outline',
    widget_progress_inactive_outline_width: 5
});
assert.strictEqual(get('inactive-outline-width-wrap').hidden, false);
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_inactive_outline_width, 5);
for (const treatment of ['filled', 'hidden', 'auto', 'outline']) {
    get('inactive-style').value = treatment;
    get('inactive-style').dispatchEvent(new context.Event('change'));
    assert.strictEqual(get('inactive-outline-width-wrap').hidden, !['auto', 'outline'].includes(treatment));
    draft = {};
    context.padWidgetEditorBuild(draft, editor);
    assert.strictEqual(draft.widget_progress_inactive_outline_width, 5);
}
for (const invalid of ['0', '11', '1.5']) {
    get('inactive-outline-width').value = invalid;
    assert.throws(() => context.padWidgetEditorBuild({}, editor), /supported range/);
}
get('inactive-outline-width-reset').dispatchEvent(new context.Event('click'));
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_inactive_outline_width, 2);

context.padWidgetEditorsLoad({ widget_type: 'progress' });
assert.strictEqual(get('min').value, '0');
assert.strictEqual(get('scale-help').hidden, true);
assert.strictEqual(get('order-help').hidden, true);
for (let reference = 1; reference <= 3; reference++)
    assert.strictEqual(get('ref-' + reference + '-value').value, '');
const signed = {
    widget_type: 'progress',
    widget_progress_min: '-3', widget_progress_max: '3', widget_progress_units: '60',
    widget_data_binding: '0.4', widget_data_binding_2: '-0.6',
    widget_progress_ref_1_value: '0', widget_progress_ref_1_color: '#FFFFFF', widget_progress_ref_1_pattern: 0,
    widget_progress_ref_2_value: '[pad:limit]', widget_progress_ref_2_color: '[pad:color]', widget_progress_ref_2_pattern: 2,
    widget_progress_ref_3_value: '-2', widget_progress_ref_3_color: '#00FFFF', widget_progress_ref_3_pattern: 1
};
get('order').options = ['rows', 'columns', 'random', 'snake_rows'].map(value => ({ value }));
context.padWidgetEditorsLoad(signed);
assert.strictEqual(get('scale-help').hidden, false);
assert.strictEqual(get('order-help').hidden, false);
assert.strictEqual(get('order').options.find(option => option.value === 'random').disabled, true);
draft = { widget_progress_diverging: true };
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_diverging, undefined);
for (const key of Object.keys(signed).filter(key => key !== 'widget_type'))
    assert.strictEqual(draft[key], signed[key]);
get('min').value = '0';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /nonnegative/);
get('min').value = '-3';
get('max').value = '-1';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /nonnegative/);
get('max').value = '3';
get('invert').checked = true;
assert.throws(() => context.padWidgetEditorBuild({}, editor), /cannot be inverted/);
get('invert').checked = false;
get('order').value = 'random';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /Rows or Columns/);
get('order').value = 'rows';
get('ref-2-value').value = '12oops';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /finite number/);
get('ref-2-value').value = '[pad:limit]';
get('ref-2-pattern').value = '3';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /Solid, Dotted, or Dashed/);
get('ref-2-pattern').value = '2';
get('ref-2-color').value = '[' + 'x'.repeat(63) + ']';
assert.throws(() => context.padWidgetEditorBuild({}, editor), /color/);
get('ref-2-color').value = '[pad:color]';
get('preset').value = 'soft_waffle';
get('preset').dispatchEvent(new context.Event('change'));
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_min, '-3');
assert.strictEqual(draft.widget_progress_max, '3');
assert.strictEqual(draft.widget_progress_diverging, undefined);
assert.strictEqual(draft.widget_progress_ref_2_value, '[pad:limit]');
assert.strictEqual(draft.widget_progress_ref_2_color, '[pad:color]');
assert.strictEqual(draft.widget_progress_ref_2_pattern, 2);
for (let reference = 1; reference <= 3; reference++)
    get('ref-' + reference + '-value-reset').dispatchEvent(new context.Event('click'));
draft = {};
context.padWidgetEditorBuild(draft, editor);
assert.strictEqual(draft.widget_progress_ref_1_value, undefined);
context.padWidgetEditorsLoad({
    widget_type: 'progress', widget_progress_ref_1_value: '0', widget_progress_order: 'random'
});
assert.strictEqual(get('order').value, 'random');
assert.throws(() => context.padWidgetEditorBuild({}, editor), /Rows or Columns/);
get('ref-1-value-reset').dispatchEvent(new context.Event('click'));
assert.strictEqual(get('order-help').hidden, true);
assert.strictEqual(get('order').options.find(option => option.value === 'random').disabled, false);
context.padWidgetEditorBuild({}, editor);

context.padWidgetEditorsLoad({
    widget_type: 'progress', widget_progress_min: '-60', widget_progress_max: '-10',
    widget_data_binding: '-35', widget_progress_invert: true, widget_progress_order: 'random'
});
assert.strictEqual(get('scale-help').hidden, true);
assert.strictEqual(get('order').options.find(option => option.value === 'random').disabled, false);
context.padWidgetEditorBuild({}, editor);
get('max').value = '60';
get('max').dispatchEvent(new context.Event('input'));
assert.strictEqual(get('scale-help').hidden, false);
assert.strictEqual(get('order').options.find(option => option.value === 'random').disabled, true);
assert.throws(() => context.padWidgetEditorBuild({}, editor), /cannot be inverted/);
get('invert').checked = false;
assert.throws(() => context.padWidgetEditorBuild({}, editor), /Rows or Columns/);
get('order').value = 'rows';
context.padWidgetEditorBuild({}, editor);
get('min-reset').dispatchEvent(new context.Event('click'));
assert.strictEqual(get('min').value, '0');
assert.strictEqual(get('scale-help').hidden, true);
assert.strictEqual(get('order').options.find(option => option.value === 'random').disabled, false);

context.padWidgetEditorsLoad({ widget_type: 'progress', widget_progress_max: '[pad:maximum]' });
assert.strictEqual(get('scale-help').hidden, true);
assert.strictEqual(get('order-help').hidden, true);
context.padWidgetEditorBuild({}, editor);

for (const range of [
    { widget_progress_min: '[pad:minimum]', widget_progress_max: '60' },
    { widget_progress_min: '-60', widget_progress_max: '[pad:maximum]' },
    { widget_progress_min: '[pad:minimum]', widget_progress_max: '[pad:maximum]' }
]) {
    context.padWidgetEditorsLoad({
        widget_type: 'progress', ...range, widget_data_binding: '12', widget_data_binding_2: '-6'
    });
    assert.strictEqual(get('scale-help').hidden, false);
    draft = {};
    context.padWidgetEditorBuild(draft, editor);
    assert.strictEqual(draft.widget_data_binding_2, '-6');
    assert.strictEqual(draft.widget_progress_min, range.widget_progress_min);
    assert.strictEqual(draft.widget_progress_max, range.widget_progress_max);
    assert.strictEqual(draft.widget_progress_diverging, undefined);
}
console.log('portal_widget_progress: PASS');

const assert = require('assert');
const fs = require('fs');
const vm = require('vm');

const context = {
    validateBinding(v) {
        return v.indexOf('[bad') !== -1
            ? { valid: false, errors: [{ message: 'Unknown binding scheme' }] }
            : { valid: true, errors: [] };
    }
};
vm.createContext(context);
vm.runInContext(fs.readFileSync('src/app/web/portal_widget_editor.js', 'utf8'), context);
vm.runInContext(fs.readFileSync('src/app/web/portal_widget_gauge.js', 'utf8'), context);
vm.runInContext(fs.readFileSync('src/app/web/portal_widget_bar_chart.js', 'utf8'), context);
vm.runInContext(fs.readFileSync('src/app/web/portal_pad_colors.js', 'utf8'), context);

const norm = context.padColorNormalizeLiteral;
assert.strictEqual(norm('#4caf50'), '#4CAF50');
assert.strictEqual(norm('4CAF50'), '#4CAF50');
assert.strictEqual(norm('0xff0000'), '#FF0000');
assert.strictEqual(norm('#fff'), '#FFFFFF');
assert.strictEqual(norm(' #1a2 '), '#11AA22');
context.namedColors['media-bg'] = '#263238';
assert.strictEqual(context.padColorPreview('[color:media-bg]', '#000000'), '#263238');
assert.strictEqual(context.padColorPreview('[color:unknown]', '#000000'), '#FF00FF');
assert.strictEqual(context.padColorToHex('[color:media-bg]', '#000000'), '[color:media-bg]');
assert.strictEqual(context.padColorValue('[color:media-bg]'), '[color:media-bg]');
context.namedColors['media-bg'] = '#123456';
assert.strictEqual(context.padColorPreview('[color:media-bg]'), '#123456');
context.namedColors = Object.create(null);
for (const bad of ['', 'red', '#12', '#1234', '#GGGGGG', '#FF000080', '[ha:sensor.invalid]']) {
    assert.strictEqual(norm(bad), null, bad);
}

const check = context.padColorCheck;
assert.deepStrictEqual({ ...check('#fff', 0) }, { value: '#FFFFFF', error: '' });
assert.deepStrictEqual({ ...check('', 0) }, { value: '', error: '' });
assert.match(check('red', 0).error, /Not a color/);
assert.match(check('transparent', 0).error, /Not a color/);
assert.strictEqual(context.padColorToHex('transparent', '#333333'), '#333333');
for (const value of ['', '0', '50', '100']) {
    const result = context.padOpacityCheck(value);
    assert.strictEqual(result.error, '');
    assert.strictEqual(result.value, value === '' ? null : Number(value));
}
for (const value of ['-1', '101', '1.5', 'no', '[ha:sensor.invalid]']) assert(context.padOpacityCheck(value).error);
assert.match(context.padOpacitySwatchBackground('#123456', 50), /rgba\(18,52,86,0.5\).*conic-gradient/);
assert.strictEqual(check('[expr:1]', 0).error, '');
assert.match(check('[expr:1]', 0, false).error, /requires a color/);
assert.strictEqual(check('#abc', 0, false).value, '#AABBCC');
assert.strictEqual(check('#abc', 0, false).error, '');
assert.doesNotMatch(check('red', 0, false).error, /binding/);
assert.strictEqual(check('[expr:1]', 0, true).error, '');
assert.strictEqual(check('[bad:x]', 0).error, 'Unknown binding scheme');
assert.match(check('[expr:threshold([ha:sensor.t],"#000000",1,"#FFFFFF")]', 20).error, /Too long/);

const expr = '[expr:threshold([ha:sensor.sensor;attributes.a,b], "#4CAF50", 25, "#ff9800", [pad:hi], "#F44336")]';
assert.deepStrictEqual({ ...check(expr, 191) }, { value: expr, error: '' });

const elements = {};
for (const selector of ['#cp-named-section', '#cp-named-grid', '#cp-base', '#cp-base-summary', '#cp-base-body', '#cp-color-editor', '#cp-fill', '#cp-fill-geometry', '#cp-fx', '#cp-input-label', '#cp-input', '#cp-recent-grid', '#cp-recent-heading', '#cp-opacity-wrap', '#cp-opacity', '#cp-opacity-value']) {
    elements[selector] = { style: {}, children: [], value: '', focus() {}, replaceChildren() { this.children = []; }, appendChild(child) { this.children.push(child); } };
}
Object.defineProperty(elements['#cp-recent-grid'], 'innerHTML', { set() { this.children = []; } });
const dialog = { pop: {
    style: {}, querySelector(selector) { return elements[selector]; }, querySelectorAll() { return []; }
}, bd: { style: {} } };
const body = { appendChild(child) { child.parentNode = this; } };
context.document = { activeElement: null, body };
context.padState = { editCol: 1, editRow: 1 };
context.padGetEffectiveDefault = () => 100;
context.padColorPopoverCreate = () => dialog;
context.padColorPopoverValidate = () => {};
context.padColorPopoverReposition = () => {};
context.padColorSwatchButton = value => ({ value });
context.padCollectUsedColors = () => ['#FFFFFF', '[expr:1]'];
context.padColorPopoverOpen({}, { value: '#FFFFFF', dataset: { allowBindings: 'false' }, closest() { return null; } });
assert.strictEqual(dialog.pop.parentNode, body);
assert.strictEqual(elements['#cp-fx'].hidden, true);
assert.strictEqual(elements['#cp-input-label'].textContent, 'Color');
assert.strictEqual(elements['#cp-input'].placeholder, '#RRGGBB');
assert.strictEqual(elements['#cp-recent-grid'].children.length, 1);
const modalHost = { appendChild(child) { child.parentNode = this; } };
context.padColorPopoverOpen({}, { value: '[expr:1]', dataset: {}, closest() { return modalHost; } });
assert.strictEqual(dialog.pop.parentNode, modalHost, 'The shared picker must be interactive inside a native modal');
assert.strictEqual(dialog.bd.parentNode, modalHost);
assert.strictEqual(elements['#cp-fx'].hidden, false);
assert.strictEqual(elements['#cp-input-label'].textContent, 'Color or expression');
assert.strictEqual(elements['#cp-recent-grid'].children.length, 2);
const waveform = fs.readFileSync('src/app/web/_widget_waveform.html', 'utf8');
assert.strictEqual((waveform.match(/data-allow-bindings="false"/g) || []).length, 0);
assert.strictEqual((waveform.match(/maxlength="11"/g) || []).length, 6);
for (const widget of ['rocker', 'numericrocker']) {
    const markup = fs.readFileSync('src/app/web/_widget_' + widget + '.html', 'utf8');
    assert.match(markup, /class="bc-input" data-allow-bindings="false"/);
}
const sparkline = fs.readFileSync('src/app/web/_widget_sparkline.html', 'utf8');
for (let reference = 1; reference <= 3; reference++) {
    assert.match(sparkline, new RegExp('<input type="number" id="pad-edit-sparkline-ref-' + reference + '-y" step="any"'));
}
for (const identifier of ['min-label', 'max-label', 'ref-1', 'ref-2', 'ref-3']) {
    assert.match(sparkline, new RegExp('id="pad-edit-sparkline-' + identifier + '-color"[^>]*maxlength="63"'));
    assert.match(sparkline, new RegExp('<label for="pad-edit-sparkline-' + identifier + '-color">Color(?:\\s|</label>)'));
}
const barChart = fs.readFileSync('src/app/web/_widget_bar_chart.html', 'utf8');
assert.match(barChart, /id="pad-edit-widget-bar-bg-color"[^>]*maxlength="63"/);

assert.strictEqual(context.padFillPattern('unknown'), 'none');
assert.strictEqual(context.padFillPattern('none'), 'none');
assert.strictEqual(context.padFillPattern('checkerboard'), 'checkerboard');
assert.strictEqual(context.padFillGeometry(-1, 8, 2, 64), 2);
assert.strictEqual(context.padFillGeometry(1000, 8, 2, 64), 64);
assert.strictEqual(context.padFillGeometry('bad', 8, 2, 64), 8);
const fillInputs = new Map();
context.PAD_FIRMWARE_DEFAULTS = { widget_track_outline_width: 0, widget_track_outline_color: '#000000' };
for (const [id, value] of Object.entries({
    'pad-edit-widget-type': 'bar_chart', 'pad-edit-pattern-spacing': '8', 'pad-edit-pattern-stroke': '1',
    'pad-edit-track-outline-width': '0', 'pad-edit-track-outline-color': '#000000', 'pad-edit-track-radius': '4'
})) fillInputs.set(id, { id, value, dataset: {}, style: {}, dispatchEvent() {} });
for (const id of ['pad-edit-pattern-geometry', 'pad-edit-pattern-stroke-wrap', 'pad-edit-track-outline'])
    fillInputs.set(id, { style: {} });
const patternsSection = { dataset: {}, open: false };
fillInputs.set('pad-edit-patterns-section', patternsSection);
const fillControls = ['bg', 'widget_bar', 'widget_bar_2'].map((prefix, index) => {
    const selection = { value: 'none' };
    const color = { id: 'pattern-color-' + index, value: '#000000', dispatchEvent() {} };
    const colorWrap = { style: {} };
    fillInputs.set(color.id, color);
    return {
        dataset: { patternField: index === 2 ? 'widget_bar_pattern_2' : prefix + '_pattern',
            colorField: index === 2 ? 'widget_bar_pattern_color_2' : prefix + '_pattern_color' },
        querySelector(selector) { return selector === 'select' ? selection : selector === '.bc-input' ? color : colorWrap; }
    };
});
context.document = { querySelectorAll() { return fillControls; }, getElementById(id) { return fillInputs.get(id); } };
context.Event = class {};
context.padFillLoad({});
const oldFill = {};
context.padFillBuild(oldFill, 'bar_chart');
assert.deepStrictEqual(oldFill, {});
assert.strictEqual(fillInputs.get('pad-edit-pattern-geometry').style.display, '');
assert.strictEqual(fillInputs.get('pad-edit-pattern-stroke').disabled, true);
assert.strictEqual(patternsSection.open, false);
const patternButton = { bg_color: '#FFFFFF', bg_pattern: 'dots', bg_pattern_color: '#FFFFFF',
    widget_bar_pattern: 'diagonal', widget_bar_pattern_color: '[pad:color]',
    widget_bar_pattern_2: 'checkerboard', widget_bar_pattern_color_2: '#123456',
    pattern_spacing: 4, pattern_stroke_width: 8, widget_track_outline_width: 3, widget_track_outline_color: '[pad:outline]' };
context.padFillLoad(patternButton);
assert.strictEqual(patternsSection.open, true);
patternsSection.open = false;
context.padFillRefreshVisibility();
assert.strictEqual(patternsSection.open, false);
context.padFillLoad(patternButton);
assert.strictEqual(patternsSection.open, true);
const savedFill = { bg_color: patternButton.bg_color };
context.padFillBuild(savedFill, 'bar_chart');
assert.strictEqual(savedFill.bg_pattern_color, '#FFFFFF');
assert.strictEqual(savedFill.bg_color, '#FFFFFF');
assert.strictEqual(savedFill.widget_bar_pattern_color, '[pad:color]');
assert.strictEqual(savedFill.widget_bar_pattern_2, 'checkerboard');
assert.strictEqual(savedFill.pattern_stroke_width, 4);
assert.strictEqual(savedFill.widget_track_outline_color, '[pad:outline]');
fillControls[0].querySelector('select').value = 'none';
const plainFill = {};
context.padFillBuild(plainFill, 'gauge');
assert.strictEqual(plainFill.bg_pattern, undefined);
assert.strictEqual(plainFill.bg_pattern_color, '#FFFFFF');
assert.strictEqual(plainFill.widget_bar_pattern, undefined);
const gaugeFill = {};
context.padFillBuild(gaugeFill, 'gauge');
assert.strictEqual(gaugeFill.widget_bar_track_radius, undefined);

for (const [type, defaultWidth] of [['bar_chart', 0], ['gauge', 2]]) {
    context.PAD_FIRMWARE_DEFAULTS = { widget_track_outline_width: defaultWidth, widget_track_outline_color: '#123456' };
    fillInputs.get('pad-edit-widget-type').value = type;
    for (const controls of fillControls) {
        controls.querySelector('select').value = 'none';
        controls.dataset.colorSet = '';
    }
    context.padFillLoad({});
    assert.strictEqual(fillInputs.get('pad-edit-track-outline-width').value, defaultWidth);
    const defaultFill = {};
    context.padFillBuild(defaultFill, type);
    assert.strictEqual(defaultFill.widget_track_outline_width, undefined);
    assert.strictEqual(defaultFill.widget_track_outline_color, undefined);
    context.padFillLoad({ widget_track_outline_width: defaultWidth, widget_track_outline_color: '#123456' });
    const explicitFill = {};
    context.padFillBuild(explicitFill, type);
    assert.strictEqual(explicitFill.widget_track_outline_width, defaultWidth);
    assert.strictEqual(explicitFill.widget_track_outline_color, '#123456');
    context.padFillLoad({});
    fillInputs.get('pad-edit-track-outline-width').value = String(defaultWidth === 0 ? 2 : 0);
    const changedFill = {};
    context.padFillBuild(changedFill, type);
    assert.strictEqual(changedFill.widget_track_outline_width, defaultWidth === 0 ? 2 : 0);
    fillInputs.get('pad-edit-track-outline-width').value = String(defaultWidth);
    fillInputs.get('pad-edit-track-outline-width').dataset.explicit = '1';
    const touchedFill = {};
    context.padFillBuild(touchedFill, type);
    assert.strictEqual(touchedFill.widget_track_outline_width, defaultWidth);
}
context.PAD_FIRMWARE_DEFAULTS = {};

const pickerBody = { contains() { return false; }, appendChild(child) { child.parentNode = this; } };
const pickerContext = { Event: class {}, clearTimeout() {}, document: { body: pickerBody } };
vm.createContext(pickerContext);
vm.runInContext(fs.readFileSync('src/app/web/portal_pad_colors.js', 'utf8'), pickerContext);
pickerContext.padFillRefreshVisibility = () => {};
const selection = { value: 'none' };
const patternColor = { value: '#000000' };
const controls = { dataset: {}, querySelector(selector) { return selector === 'select' ? selection : patternColor; } };
let applyEvents = 0;
const target = { value: '#FFFFFF', maxLength: 191, dispatchEvent() {
    applyEvents++;
    assert.strictEqual(selection.value, 'dots');
    assert.strictEqual(patternColor.value, '#123456');
    assert.strictEqual(this.value, '#AABBCC');
} };
function draft() {
    return { target, fill: { controls, base: '#abc', color: '#123456', pattern: 'dots', originalColor: '#000000' },
        pop: { style: {} }, bd: { style: {} } };
}
pickerContext._cpPopover = draft();
pickerContext.padColorPopoverClose();
assert.strictEqual(pickerContext._cpPopover.pop.parentNode, pickerBody, 'Closing must preserve the singleton when its dialog is removed');
assert.strictEqual(pickerContext._cpPopover.bd.parentNode, pickerBody);
assert.strictEqual(target.value, '#FFFFFF');
assert.strictEqual(selection.value, 'none');
assert.strictEqual(patternColor.value, '#000000');
assert.strictEqual(applyEvents, 0);
pickerContext._cpPopover = draft();
pickerContext.padColorPopoverApply('#123456');
assert.strictEqual(applyEvents, 1);
assert.strictEqual(controls.dataset.colorSet, '1');
assert.strictEqual(pickerContext._cpPopover.fill, null);

const spacingInput = { value: '8' };
const strokeInput = { value: '1' };
controls.querySelector = selector => ({
    select: selection, '.bc-input': patternColor,
    '[data-fill-spacing]': spacingInput, '[data-fill-stroke]': strokeInput
})[selector];
target.dataset = { allowBindings: 'false', fillControls: 'dialog-pattern' };
pickerContext._cpPopover = draft();
pickerContext._cpPopover.fill.geometry = { spacing: 12, stroke: 2 };
pickerContext.padColorPopoverClose();
assert.strictEqual(spacingInput.value, '8');
assert.strictEqual(strokeInput.value, '1');
pickerContext._cpPopover = draft();
pickerContext._cpPopover.fill.geometry = { spacing: 12, stroke: 2 };
pickerContext.padColorPopoverApply('#123456');
assert.strictEqual(spacingInput.value, 12);
assert.strictEqual(strokeInput.value, 2);
assert.strictEqual(applyEvents, 2);
pickerContext._cpPopover = draft();
pickerContext._cpPopover.fill.color = '[expr:1]';
pickerContext.padColorPopoverApply('#123456');
assert.strictEqual(applyEvents, 2);
pickerContext.padColorPopoverClose();
pickerContext.document.getElementById = id => id === 'dialog-pattern' ? controls : null;
assert.strictEqual(pickerContext.padColorFillControls(target), controls);
const background = pickerContext.padFillBackground('diagonal', '#123456', 12, 2);
assert.match(background.image, /repeating-linear-gradient\(135deg,#123456 0 2px,transparent 2px 12px\)/);
assert.strictEqual(background.size, 'auto');
assert.deepStrictEqual({ ...pickerContext.padFillBackground('none', '#123456', 12, 2) },
    { image: 'none', size: 'auto' });

const pickerNodes = {};
for (const id of ['cp-warning', 'cp-input', 'cp-preview', 'cp-apply', 'cp-error', 'cp-opacity', 'cp-opacity-value']) {
    pickerNodes['#' + id] = { value: '#FFFFFF', style: {},
        setAttribute() {},
        focus() { this.focused = true; }, classList: { add() {}, remove() {}, toggle() {} } };
}
pickerContext.document.createElement = () => ({
    style: {}, dataset: {}, classList: { add() {} }, setAttribute() {},
    addEventListener(type, handler) { this[type] = handler; }
});
let plainApplyEvents = 0;
const plainTarget = { value: '#FFFFFF', dataset: {}, maxLength: 191,
    dispatchEvent() { plainApplyEvents++; } };
function plainDraft() {
    return { target: plainTarget, pop: { style: { display: '' },
        querySelector: selector => pickerNodes[selector], querySelectorAll: () => [] },
    bd: { style: { display: '' } } };
}
for (const color of ['#2196F3', expr]) {
    pickerContext._cpPopover = plainDraft();
    pickerContext.padColorSwatchButton(color).click();
    assert.strictEqual(pickerNodes['#cp-input'].value, color);
    assert.strictEqual(pickerNodes['#cp-apply'].disabled, false);
    assert.strictEqual(pickerContext._cpPopover.pop.style.display, '');
    assert.strictEqual(plainTarget.value, '#FFFFFF');
    assert.strictEqual(plainApplyEvents, 0);
    pickerContext.padColorPopoverClose();
    assert.strictEqual(plainTarget.value, '#FFFFFF', 'Closing discards the staged selection');
}
pickerContext._cpPopover = plainDraft();
pickerContext.padColorSwatchButton('#2196F3').click();
pickerContext.padColorPopoverSubmit(pickerNodes['#cp-input'].value);
assert.strictEqual(plainTarget.value, '#2196F3');
assert.strictEqual(plainApplyEvents, 1);
assert.strictEqual(pickerContext._cpPopover.pop.style.display, 'none');

pickerContext._cpPopover = plainDraft();
pickerContext.padColorSwatchButton('#FF9800').click();
pickerContext.padColorPopoverDismiss();
assert.strictEqual(plainTarget.value, '#FF9800', 'Outside dismissal applies a valid selection');
assert.strictEqual(plainApplyEvents, 2);
assert.strictEqual(pickerContext._cpPopover.pop.style.display, 'none');

pickerContext._cpPopover = plainDraft();
pickerContext.padColorPopoverDismiss();
assert.strictEqual(plainApplyEvents, 2, 'An unchanged picker does not modify its target');

pickerContext._cpPopover = plainDraft();
pickerNodes['#cp-input'].value = 'invalid';
pickerContext._cpPopover.edited = true;
pickerContext.padColorPopoverDismiss();
assert.strictEqual(plainTarget.value, '#FF9800');
assert.strictEqual(pickerContext._cpPopover.pop.style.display, '');
assert.strictEqual(pickerNodes['#cp-input'].focused, true);

pickerContext._cpPopover = plainDraft();
pickerNodes['#cp-input'].value = 'transparent';
assert(pickerContext.padColorPopoverValidate(true).error);
pickerContext.padColorPopoverClose();
const opacityTarget = {
    value: '',
    dispatchEvent() {
        assert.strictEqual(plainTarget.value, '#123456', 'Observers must see the new color and opacity together');
    }
};
for (const value of ['0', '50', '100']) {
    pickerContext._cpPopover = plainDraft();
    pickerContext._cpPopover.opacityInput = opacityTarget;
    pickerContext._cpPopover.opacityDefault = 75;
    pickerNodes['#cp-input'].value = '#123456';
    pickerNodes['#cp-opacity'].value = value;
    pickerContext.padColorPopoverSubmit('#123456');
    assert.strictEqual(opacityTarget.value, value);
    assert.strictEqual(plainTarget.value, '#123456');
    assert.strictEqual(pickerNodes['#cp-opacity-value'].textContent, value + '%');
}
pickerContext._cpPopover = plainDraft();
pickerContext._cpPopover.opacityInput = opacityTarget;
pickerNodes['#cp-opacity'].value = '20';
pickerContext.padColorPopoverClose();
assert.strictEqual(opacityTarget.value, '100', 'Cancel must discard opacity along with color');
pickerContext._cpPopover = plainDraft();
pickerContext._cpPopover.opacityInput = opacityTarget;
pickerContext._cpPopover.opacityDefault = 75;
pickerNodes['#cp-opacity'].value = '101';
pickerContext.padColorPopoverSubmit('#123456');
assert.strictEqual(opacityTarget.value, '100', 'Invalid opacity must not apply');
assert.strictEqual(pickerNodes['#cp-apply'].disabled, true);
pickerContext.padColorPopoverClose();

target.dispatchEvent = function() { applyEvents++; };
pickerContext._cpPopover = draft();
pickerContext._cpPopover.fill.base = 'transparent';
pickerContext.padColorPopoverApply('transparent');
assert.strictEqual(applyEvents, 2, 'Base colors must no longer accept transparent');
pickerContext._cpPopover = draft();
pickerContext._cpPopover.fill.color = 'transparent';
pickerContext.padColorPopoverApply('#123456');
assert.strictEqual(applyEvents, 2, 'Pattern colors must not accept transparency');
pickerContext.padColorPopoverClose();

const defaultsFixture = JSON.parse(fs.readFileSync('tools/mock-data/pad-editor.json', 'utf8'));
const defaultInputs = new Map();
context.padState = { buttonDefaults: {} };
context.document = { getElementById: id => defaultInputs.get(id) || null, addEventListener() {} };
context.window = {};
context.Event = class {};
vm.runInContext(fs.readFileSync('src/app/web/portal_pad_defaults.js', 'utf8'), context);
const updateLayoutDiagram = context.padUpdateLayoutDiagram;
context.padInitLayoutDiagram = () => {};
context.padUpdateLayoutDiagram = () => {};
for (const id of ['pad-def-pad-bg-color', 'pad-def-bg-color', 'pad-def-fg-color', 'pad-def-border-color',
    'pad-def-pixel-shift-distance', 'pad-def-button-shadow-enabled']) {
    defaultInputs.set(id, { value: '', checked: false, dispatchEvent() {} });
}
const monoDefaults = { ...defaultsFixture.firmware_defaults, ...defaultsFixture.epaper_firmware_defaults };
context.padLoadButtonDefaults({ firmware_defaults: monoDefaults });
assert.strictEqual(defaultInputs.get('pad-def-bg-color').value, '#FFFFFF');
assert.strictEqual(defaultInputs.get('pad-def-fg-color').value, '#000000');
assert.strictEqual(defaultInputs.get('pad-def-pixel-shift-distance').value, 0);
assert.strictEqual(context.padGetEffectiveDefault('widget_series_color'), '#000000');
assert.strictEqual(context.padGetEffectiveDefault('pixel_shift_distance_px'), 0);
const diagramProperties = {};
defaultInputs.set('pad-layout-diagram', { style: {
    setProperty(name, value) { diagramProperties[name] = value; }
} });
context.namedColors['media-bg'] = '#123456';
defaultInputs.get('pad-def-pad-bg-color').value = '[color:media-bg]';
context.padState.buttonDefaults.bg_color = '[color:media-bg]';
const buttonBackgroundInput = defaultInputs.get('pad-def-bg-color');
defaultInputs.delete('pad-def-bg-color');
updateLayoutDiagram();
assert.strictEqual(diagramProperties['--layout-pad-bg'], '#123456',
    'Draft named colors must resolve in the layout diagram');
assert.strictEqual(diagramProperties['--layout-button-bg'], '#123456',
    'Named defaults must resolve even when their controls are in another fragment');
defaultInputs.set('pad-def-bg-color', buttonBackgroundInput);
defaultInputs.delete('pad-layout-diagram');
context.namedColors = Object.create(null);
context.padLoadButtonDefaults({ firmware_defaults: monoDefaults });
defaultInputs.get('pad-def-pixel-shift-distance').value = '0';
assert.deepStrictEqual(JSON.parse(JSON.stringify(context.padCollectButtonDefaults())), {});
context.padLoadButtonDefaults({ firmware_defaults: defaultsFixture.firmware_defaults,
    pixel_shift_distance_px: 0, button_shadow_enabled: false, bg_color: '#ABCDEF' });
assert.strictEqual(context.padGetEffectiveDefault('pixel_shift_distance_px'), 0);
assert.strictEqual(context.padGetEffectiveDefault('button_shadow_enabled'), false);
assert.strictEqual(context.padGetEffectiveDefault('bg_color'), '#ABCDEF');
assert.strictEqual(context.padState.buttonDefaults.firmware_defaults, undefined);
const saved = JSON.parse(JSON.stringify(context.padCollectButtonDefaults()));
assert.strictEqual(saved.bg_color, '#ABCDEF');
assert.strictEqual(saved.pixel_shift_distance_px, 0);
assert.strictEqual(saved.button_shadow_enabled, false);
assert.strictEqual(saved.firmware_defaults, undefined);
defaultInputs.get('pad-def-pixel-shift-distance').value = '';
assert.strictEqual(context.padCollectButtonDefaults().pixel_shift_distance_px, undefined,
    'Cleared numeric overrides must inherit rather than save zero');

for (const id of ['pad-def-border-width', 'pad-def-corner-radius', 'pad-def-content-pad']) {
    defaultInputs.set(id, { value: '', checked: false, dispatchEvent() {} });
}
context.padLoadButtonDefaults({ firmware_defaults: monoDefaults, border_width: 0, corner_radius: 0, content_pad: 0 });
for (const id of ['pad-def-border-width', 'pad-def-corner-radius', 'pad-def-content-pad']) {
    assert.strictEqual(defaultInputs.get(id).value, 0);
    defaultInputs.get(id).value = '0';
}
const zeroAppearance = JSON.parse(JSON.stringify(context.padCollectButtonDefaults()));
assert.strictEqual(zeroAppearance.border_width, '0');
assert.strictEqual(zeroAppearance.corner_radius, '0');
assert.strictEqual(zeroAppearance.content_pad, '0');

defaultInputs.set('pad-def-icon-position', { value: '' });
context.padLoadButtonDefaults({ firmware_defaults: defaultsFixture.firmware_defaults });
assert.strictEqual(defaultInputs.get('pad-def-icon-position').value, 'left');
assert.strictEqual(context.padCollectButtonDefaults().icon_position, undefined);
defaultInputs.get('pad-def-icon-position').value = 'above';
assert.strictEqual(context.padCollectButtonDefaults().icon_position, 'above');
context.padLoadButtonDefaults({ firmware_defaults: defaultsFixture.firmware_defaults, icon_position: 'above' });
assert.strictEqual(defaultInputs.get('pad-def-icon-position').value, 'above');
defaultInputs.set('pad-def-bg-opacity', { value: '' });
context.padLoadButtonDefaults({ firmware_defaults: defaultsFixture.firmware_defaults, bg_opacity: 0 });
assert.strictEqual(defaultInputs.get('pad-def-bg-opacity').value, 0);
defaultInputs.get('pad-def-bg-opacity').value = '0';
assert.strictEqual(context.padCollectButtonDefaults().bg_opacity, 0);
assert.strictEqual(context.padEffectiveBgOpacity(), 0);
assert.strictEqual(context.padEffectiveBgOpacity(100), 100);
defaultInputs.get('pad-def-bg-opacity').value = '';
assert.strictEqual(context.padCollectButtonDefaults().bg_opacity, undefined);
defaultInputs.get('pad-def-bg-opacity').value = '101';
assert.throws(() => context.padCollectButtonDefaults(), /whole percentage/);

const backgroundInput = { value: '#333333', classList: { contains: () => true }, dispatchEvent() {} };
const backgroundOpacity = { value: '0' };
const backgroundReset = { style: {} };
defaultInputs.set('pad-edit-bg-color', backgroundInput);
defaultInputs.set('pad-edit-bg-opacity', backgroundOpacity);
defaultInputs.set('pad-edit-bg-color-reset', backgroundReset);
context.padUpdateResetHints();
assert.strictEqual(backgroundReset.style.display, 'inline', 'An explicit opacity keeps the background reset available');
context.padResetAppearance('pad-edit-bg-color', 'bg_color');
assert.strictEqual(backgroundInput.value, context.padGetEffectiveDefault('bg_color'));
assert.strictEqual(backgroundOpacity.value, '', 'Reset background must clear its opacity override too');
assert.strictEqual(backgroundReset.style.display, 'none');

{
    const inputs = new Map();
    const labels = new Map();
    const selectorContext = {
        TextEncoder, Event: class { constructor(type) { this.type = type; } },
        PAD_FIRMWARE_DEFAULTS: { widget_track_color: '#111111', widget_option_selected_fg_color: '#FFFFFF', widget_option_selected_bg_color: '#00AA00' },
        deviceInfoCache: { list_sources: [{ token: '[brew:templates]', title: 'Brew templates' }] },
        padWorkspaceEdit() {},
        padActionPrefixes: () => [],
        padGetEffectiveDefault: () => '#222222',
        padLabelToInput: value => value,
        padLabelFromInput: id => inputs.get(id).value,
        document: {
            getElementById(id) {
                if (!inputs.has(id)) {
                    const listeners = {};
                    const classes = new Set();
                    const swatch = { style: {}, classList: {
                        add: value => classes.add(value), remove: value => classes.delete(value),
                        contains: value => classes.has(value)
                    } };
                    const container = { dataset: {}, querySelector: () => swatch };
                    inputs.set(id, {
                        id, value: '', checked: false, dataset: {}, container, swatch,
                        children: [],
                        replaceChildren() { this.children = []; },
                        appendChild(child) { this.children.push(child); },
                        addEventListener(type, handler) { (listeners[type] ||= []).push(handler); },
                        dispatchEvent(event) { (listeners[event.type] || []).forEach(handler => handler(event)); },
                        closest() { return container; }
                    });
                }
                return inputs.get(id);
            },
            querySelector(selector) {
                if (!labels.has(selector)) labels.set(selector, { textContent: 'Color',
                    appendChild(child) { inputs.set(child.id, child); } });
                return labels.get(selector);
            },
            createElement() {
                return { style: {}, setAttribute() {}, addEventListener(type, handler) { this[type] = handler; } };
            }
        }
    };
    vm.createContext(selectorContext);
    for (const file of ['portal_widget_editor.js', 'portal_pad_colors.js', 'portal_widget_option_selector.js'])
        vm.runInContext(fs.readFileSync('src/app/web/' + file, 'utf8'), selectorContext);
    const editor = selectorContext.padWidgetEditor('option_selector');
    editor.init();
    assert.strictEqual(inputs.get('pad-edit-option-collection').children.length, 2);
    selectorContext.padWidgetEditorsLoad({
        widget_type: 'option_selector',
        widget_option_group_color: '[pad:color]',
        widget_option_background_color: '#334455',
        widget_option_selected_fg_color: '#FFFFFF',
        widget_option_selected_bg_color: '#123456',
        widget_option_bg_color: '#ABCDEF'
    });
    assert.strictEqual(inputs.get('pad-edit-option-2-bg_color').swatch.style.background, '#334455');
    assert.strictEqual(inputs.get('pad-edit-option-2-fg_color').swatch.style.background, '#222222');
    assert.strictEqual(inputs.get('pad-edit-option-group-color').swatch.classList.contains('bc-binding'), true);
    selectorContext.namedColors.warning = '#EF4444';
    selectorContext.padSetBindableColor('pad-edit-option-group-color', '[color:warning]');
    assert.strictEqual(inputs.get('pad-edit-option-group-color').swatch.style.background, '#EF4444');
    const namedWidget = {};
    selectorContext.padWidgetEditorBuild(namedWidget, editor);
    assert.strictEqual(namedWidget.widget_option_group_color, '[color:warning]');
    for (const id of ['pad-edit-option-group-color', 'pad-edit-option-selected-fg',
        'pad-edit-option-selected-bg', 'pad-edit-option-1-bg_color', 'pad-edit-option-background-color']) {
        const color = inputs.get(id);
        const reset = inputs.get(id + '-reset');
        assert.strictEqual(reset.style.display, 'inline');
        reset.click();
        assert.strictEqual(color.value, '');
        assert.strictEqual(reset.style.display, 'none');
    }
    assert.strictEqual(inputs.get('pad-edit-option-group-color').swatch.style.background, '#111111');
    assert.strictEqual(inputs.get('pad-edit-option-selected-fg').swatch.style.background, '#FFFFFF');
    assert.strictEqual(inputs.get('pad-edit-option-selected-bg').swatch.style.background, '#00AA00');
    selectorContext.PAD_FIRMWARE_DEFAULTS.widget_option_selected_bg_color = '#000000';
    selectorContext.padWidgetEditorsLoad({ widget_type: 'option_selector' });
    assert.strictEqual(inputs.get('pad-edit-option-selected-fg').swatch.style.background, '#FFFFFF');
    assert.strictEqual(inputs.get('pad-edit-option-selected-bg').swatch.style.background, '#000000');
    assert.strictEqual(inputs.get('pad-edit-option-1-bg_color').swatch.style.background, '#111111');
    selectorContext.padSetBindableColor('pad-edit-option-background-color', '[pad:shared]');
    assert.strictEqual(inputs.get('pad-edit-option-1-bg_color').swatch.classList.contains('bc-binding'), true);
    inputs.get('pad-edit-option-background-color-reset').click();
    selectorContext.padSetBindableColor('pad-edit-fg-color', '#FEDCBA');
    assert.strictEqual(inputs.get('pad-edit-option-1-fg_color').swatch.style.background, '#FEDCBA');
    const result = {};
    selectorContext.padWidgetEditorBuild(result, editor);
    for (const key of ['widget_option_group_color', 'widget_option_selected_fg_color',
        'widget_option_selected_bg_color', 'widget_option_bg_color', 'widget_option_background_color'])
        assert.strictEqual(result[key], undefined);
    assert.strictEqual(result.widget_option_inset, 4);
    assert.strictEqual(result.widget_option_height_pct, 100);
    inputs.get('pad-edit-option-height').value = '40';
    const heightResult = {};
    selectorContext.padWidgetEditorBuild(heightResult, editor);
    assert.strictEqual(heightResult.widget_option_height_pct, 40);
    inputs.get('pad-edit-option-height').value = '0';
    assert.throws(() => selectorContext.padWidgetEditorBuild({}, editor), /Selector height/);
    selectorContext.padWidgetEditorsLoad({ widget_type: 'option_selector', ...result });
    assert.strictEqual(inputs.get('pad-edit-option-selected-fg').value, '');
    assert.strictEqual(inputs.get('pad-edit-option-1-bg_color').swatch.style.background, '#111111');

    assert.strictEqual(result.widget_option_weight, undefined);
    inputs.get('pad-edit-option-1-weight').value = '7';
    inputs.get('pad-edit-option-2-label').value = 'Battery';
    inputs.get('pad-edit-option-2-weight').value = '2';
    const weighted = {};
    selectorContext.padWidgetEditorBuild(weighted, editor);
    assert.strictEqual(weighted.widget_option_weight, 7, 'Empty weighted slots must survive saving');
    assert.strictEqual(weighted.widget_option_weight_2, 2);
    assert.strictEqual(weighted.widget_option_weight_3, undefined);
    selectorContext.padWidgetEditorsLoad({ widget_type: 'option_selector', ...weighted });
    assert.strictEqual(inputs.get('pad-edit-option-1-weight').value, '7');
    assert.strictEqual(inputs.get('pad-edit-option-2-weight').value, '2');
    assert.strictEqual(inputs.get('pad-edit-option-3-weight').value, '');
    for (const invalid of ['0', '-1', '1001', '1.5', 'not-a-number']) {
        inputs.get('pad-edit-option-1-weight').value = invalid;
        assert.throws(() => selectorContext.padWidgetEditorBuild({}, editor), /Weight must be an integer/);
    }
    inputs.get('pad-edit-option-1-weight').value = '';
    const clearedWeight = {};
    selectorContext.padWidgetEditorBuild(clearedWeight, editor);
    assert.strictEqual(clearedWeight.widget_option_weight, undefined);

    const mode = inputs.get('pad-edit-option-mode');
    const source = inputs.get('pad-edit-option-source');
    const sourceGroup = inputs.get('pad-edit-option-source-group');
    selectorContext.padWidgetEditorsLoad({
        widget_type: 'option_selector', widget_option_mode: 'bound', widget_data_binding: '[var:a|unset]'
    });
    assert.strictEqual(sourceGroup.hidden, false);
    mode.value = 'local';
    mode.dispatchEvent(new selectorContext.Event('change'));
    assert.strictEqual(sourceGroup.hidden, false, 'A saved source must remain editable in other modes');
    const local = {};
    selectorContext.padWidgetEditorBuild(local, editor);
    assert.strictEqual(local.widget_data_binding, '[var:a|unset]');
    mode.value = 'bound';
    mode.dispatchEvent(new selectorContext.Event('change'));
    assert.strictEqual(sourceGroup.hidden, false);
    assert.strictEqual(source.value, '[var:a|unset]');
    selectorContext.padWidgetEditorsLoad({ widget_type: 'option_selector', widget_option_mode: 'none' });
    assert.strictEqual(sourceGroup.hidden, true);

    inputs.get('pad-edit-option-1-label').value = 'First';
    inputs.get('pad-edit-option-2-icon').value = JSON.stringify({ kind: 'mono', source_id: 'icon' });
    const withoutValues = {};
    selectorContext.padWidgetEditorBuild(withoutValues, editor);
    assert.strictEqual(withoutValues.widget_option_label, 'First');
    assert.strictEqual(withoutValues.widget_option_value, undefined);
    assert.strictEqual(withoutValues.widget_option_icon_2.kind, 'mono');
    mode.value = 'local';
    assert.doesNotThrow(() => selectorContext.padWidgetEditorBuild({}, editor));
    mode.value = 'bound';
    assert.throws(() => selectorContext.padWidgetEditorBuild({}, editor), /required in Bound mode/);
    inputs.get('pad-edit-option-1-value').value = 'first';
    assert.throws(() => selectorContext.padWidgetEditorBuild({}, editor), /required in Bound mode/);
    inputs.get('pad-edit-option-2-value').value = 'second';
    assert.doesNotThrow(() => selectorContext.padWidgetEditorBuild({}, editor));

    const typedActions = [{ op: 'variable.set', args: { name: 'selected', value: { $template: '[event:value]' } } }];
    selectorContext.padActionPrefixes = () => ['tap-1'];
    selectorContext.actionEditorListBuild = (...args) => {
        assert.deepStrictEqual(args, [['tap-1']]);
        return typedActions;
    };
    mode.value = 'local';
    inputs.get('pad-edit-option-1-value').value = '';
    assert.strictEqual(editor.actions.buildTap(), typedActions);
    selectorContext.padWidgetEditorsLoad({
        widget_type: 'option_selector', widget_option_mode: 'bound',
        widget_data_binding: '[brew:templates]', widget_data_binding_2: '[brew:template]'
    });
    assert.strictEqual(inputs.get('pad-edit-option-collection').value, '[brew:templates]');
    assert.strictEqual(inputs.get('pad-edit-option-source-group').hidden, true);
    assert.strictEqual(inputs.get('pad-edit-option-selected-group').hidden, false);
    const collection = {};
    selectorContext.padWidgetEditorBuild(collection, editor);
    assert.strictEqual(collection.widget_data_binding, '[brew:templates]');
    assert.strictEqual(collection.widget_data_binding_2, '[brew:template]');
    inputs.get('pad-edit-option-1-label').value = 'Static';
    assert.throws(() => selectorContext.padWidgetEditorBuild({}, editor), /Remove static options/);
}

(async function testDefaultsSaveRebootWarning() {
    const controls = Array.from({ length: 4 }, () => ({ disabled: false }));
    const [saveColor, addColor] = controls;
    let submitColors;
    let finishColorSave;
    const colorMessages = [];
    const colorList = { children: [], replaceChildren() {} };
    const colorForm = {
        isConnected: true, reportValidity: () => true,
        querySelectorAll: () => controls,
        addEventListener(type, handler) { if (type === 'submit') submitColors = handler; }
    };
    addColor.addEventListener = () => {};
    const colorElements = {
        'named-colors-form': colorForm, 'named-colors-list': colorList,
        'named-colors-save': saveColor, 'named-colors-add': addColor
    };
    const colorContext = {
        window: {}, Object, document: { getElementById: id => colorElements[id] },
        padColorPopoverClose() {},
        showMessage: (message, type) => colorMessages.push({ message, type }),
        fetch: () => new Promise(resolve => { finishColorSave = resolve; })
    };
    vm.createContext(colorContext);
    vm.runInContext(fs.readFileSync('src/app/web/portal_named_colors.js', 'utf8'), colorContext);
    colorContext.namedColorsLoad = async () => { colorContext.namedColors = {}; };
    colorContext.namedColorsApply = () => {};
    await colorContext.window.init_named_colors_fragment();
    for (const ok of [true, false]) {
        const pending = submitColors({ preventDefault() {} });
        assert(controls.every(control => control.disabled), 'All palette editing controls must lock during a save');
        finishColorSave({ ok, status: 500, json: async () => ({ error: 'Storage unavailable' }) });
        await pending;
        assert(controls.every(control => !control.disabled), 'Palette controls must unlock after success or failure');
        assert.strictEqual(colorMessages.pop().type, ok ? 'success' : 'error');
    }

    const loadDefaultsFromDevice = context.padLoadButtonDefaultsFromDevice;
    context.console = { error() {} };
    context.fetch = async () => ({ ok: false, status: 503 });
    await assert.rejects(loadDefaultsFromDevice(), /HTTP 503/);
    assert.strictEqual(context.padState.appearanceDefaultsReady, false);
    context.fetch = async () => ({ ok: true, json: async () => ({ firmware_defaults: {} }) });
    await assert.rejects(loadDefaultsFromDevice(), /Invalid firmware appearance defaults/);
    context.fetch = async () => ({ ok: true, json: async () => ({ firmware_defaults: monoDefaults }) });
    await loadDefaultsFromDevice();
    assert.strictEqual(context.padState.appearanceDefaultsReady, true);
    const fragmentButton = { disabled: false, addEventListener() {} };
    const fragmentMessages = [];
    const fragmentContext = {
        window: {}, document: { getElementById: () => fragmentButton },
        padLoadButtonDefaultsFromDevice: async () => { throw new Error('Defaults unavailable'); },
        showMessage: (message, type) => fragmentMessages.push({ message, type })
    };
    vm.createContext(fragmentContext);
    vm.runInContext(fs.readFileSync('src/app/web/portal_fragment_init.js', 'utf8'), fragmentContext);
    fragmentContext.window.init_button_defaults_fragment();
    assert.strictEqual(fragmentButton.disabled, true);
    await new Promise(resolve => setImmediate(resolve));
    assert.strictEqual(fragmentButton.disabled, true);
    assert.match(fragmentMessages[0].message, /Defaults unavailable/);
    assert.strictEqual(fragmentMessages[0].type, 'error');
    let pendingCalls = 0;
    const messages = [];
    const stages = [];
    const operationErrors = [];
    context.portalOperation = {
        async run(options, action) {
            try {
                return await action({ stage: message => stages.push(message) });
            } catch (error) {
                operationErrors.push(error.message);
            }
        }
    };
    context.padCollectButtonDefaults = () => ({
        ...(context.padState.buttonDefaults || {}), base_text_size: 30
    });
    let regenerationCalls = 0;
    context.padRegenerateAllSavedIcons = async () => { ++regenerationCalls; };
    context.padRenderGrid = () => {};
    context.setPendingReboot = () => { ++pendingCalls; };
    context.showMessage = (message, type) => messages.push({ message, type });
    context.padState.appearanceDefaultsReady = true;
    const savedSections = [];
    context.fetch = async (url) => { savedSections.push(url); return { ok: true }; };
    context.padLoadButtonDefaultsFromDevice = async () => context.padLoadButtonDefaults({
        typography_status: { reboot_required: false }
    });
    await context.padSaveButtonDefaults('fonts');
    assert.strictEqual(savedSections.pop(), '/api/component/fonts/config');
    assert.strictEqual(pendingCalls, 0);
    assert.strictEqual(regenerationCalls, 0);
    assert.strictEqual(messages.pop().type, 'success');
    assert.deepStrictEqual(stages, ['Saving defaults', 'Refreshing defaults']);

    context.padLoadButtonDefaultsFromDevice = async () => context.padLoadButtonDefaults({
        typography_status: { reboot_required: true }
    });
    await context.padSaveButtonDefaults();
    assert.strictEqual(pendingCalls, 1);
    assert.strictEqual(messages.length, 0);

    context.fetch = async () => ({ ok: false, status: 500, json: async () => ({ error: 'Save failed' }) });
    context.console = { error() {} };
    await context.padSaveButtonDefaults();
    assert.strictEqual(pendingCalls, 1);
    assert.strictEqual(messages.length, 0);
    assert.deepStrictEqual(operationErrors, ['Save failed: Save failed']);

    context.fetch = async () => ({ ok: true });
    context.padCollectButtonDefaults = () => ({ content_pad: '12' });
    context.padLoadButtonDefaultsFromDevice = async () => context.padLoadButtonDefaults({
        content_pad: '12', typography_status: { reboot_required: true }
    });
    context.padRegenerateAllSavedIcons = async operation => {
        assert.strictEqual(typeof operation.stage, 'function');
        throw new Error('Icon upload failed');
    };
    await context.padSaveButtonDefaults();
    assert.strictEqual(pendingCalls, 1);
    assert.strictEqual(messages.length, 0);
    assert.strictEqual(operationErrors.pop(), 'Defaults saved, but follow-up failed: Icon upload failed');
    console.log('portal_pad_colors: PASS');
})().catch(error => { console.error(error); process.exitCode = 1; });

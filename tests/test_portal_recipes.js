const assert = require('assert');
const fs = require('fs');
const vm = require('vm');
const path = require('path');
const { execFileSync } = require('child_process');

const context = { console, Blob, Set, URL };
context.window = context;
vm.createContext(context);
vm.runInContext(
    fs.readFileSync('src/app/web/portal_recipes.js', 'utf8') +
    '\nthis.recipeLoadCatalogJson = recipeLoadCatalogJson; this.recipeExpand = recipeExpand; this.recipeResolveLayout = recipeResolveLayout; this.recipeFindPlacement = recipeFindPlacement; this.recipeFindMinimumResize = recipeFindMinimumResize; this.recipeDeepMerge = recipeDeepMerge; this.recipeMergeBindings = recipeMergeBindings; this.recipeImpactSummary = recipeImpactSummary; this.recipePlacementSummary = recipePlacementSummary;',
    context
);

const fixture = fs.readFileSync('docs/samples/recipe-catalog.json', 'utf8');
const padOptions = [];
context.document = {
    getElementById: () => ({ appendChild: option => padOptions.push(option) }),
    createElement: () => ({}),
};
context.deviceInfoCache = { max_pads: 4, available_screens: [
    { id: 'pad_0', name: 'Kitchen' }, { id: 'pad_1', name: 'Pad 2' },
    { id: 'pad_2', name: '  ' }, { id: 'info', name: 'Device Info' },
] };
const originalLoadPad = context.recipeLoadPad;
context.recipeLoadPad = () => {};
context.recipePopulatePads();
assert.deepStrictEqual(padOptions.map(option => option.textContent), ['Pad 1: Kitchen', 'Pad 2', 'Pad 3', 'Pad 4']);
assert.deepStrictEqual(padOptions.map(option => option.value), ['0', '1', '2', '3']);
context.recipeLoadPad = originalLoadPad;
const catalog = context.recipeLoadCatalogJson(fixture);
const coffeeCatalog = context.recipeLoadCatalogJson(
    fs.readFileSync('docs/samples/coffee-scale-recipe-catalog.json', 'utf8'));
const coffeeWorkflow = context.recipeExpand(coffeeCatalog.recipes[0], {
    pad_home: 'pad_10', pad_chooser: 'pad_4', pad_guide: 'pad_6', pad_summary: 'pad_8', pad_settings: 'pad_12',
});
context.recipeValidateFullPads(coffeeWorkflow, { cols: 10, rows: 10 }, 64);
const coffeeHome = coffeeWorkflow.pads.find(entry => entry.id === 'home').config;
const coffeeSettings = coffeeWorkflow.pads.find(entry => entry.id === 'settings').config;
const coffeeChooser = coffeeWorkflow.pads.find(entry => entry.id === 'chooser').config;
const coffeeGuide = coffeeWorkflow.pads.find(entry => entry.id === 'guide').config;
const coffeeSummary = coffeeWorkflow.pads.find(entry => entry.id === 'summary').config;
const templateList = coffeeChooser.buttons.find(button => button.widget_type === 'list');
assert.strictEqual(templateList.widget_data_binding, '[brew:templates]');
assert.strictEqual(templateList.actions[0].args.template.$template, '[item:id]');
assert.strictEqual(templateList.actions[1].args.target, 'pad_6');
assert.strictEqual(coffeeChooser.buttons.find(button => button.label_center === 'Home').actions[0].args.target, 'pad_10');
assert.strictEqual(coffeeHome.buttons.find(button => button.label_center === 'Guided brews').actions[0].args.target, 'pad_4');
assert.strictEqual(coffeeHome.buttons.find(button => button.label_center === 'Settings').actions[0].args.target, 'pad_12');
assert.strictEqual(coffeeSettings.buttons.find(button => button.label_center === 'Home').actions[0].args.target, 'pad_10');
assert.strictEqual(coffeeSettings.buttons.find(button => button.widget_type === 'numericrocker')
    .widget_numericrocker_action.args.grams.$template, '[event:step]');
const calibrate = coffeeSettings.buttons.find(button => (button.actions || []).some(action => action.op === 'scale.calibrate'));
assert.deepStrictEqual(Array.from(calibrate.actions, action => action.op), ['dialog.confirm', 'scale.calibrate']);
assert.strictEqual(coffeeChooser.overlay_buttons[0].actions[0].args.target, 'pad_6');
assert.strictEqual(coffeeGuide.buttons.find(button => button.label_center === 'Templates').actions[0].args.target, 'pad_4');
assert.strictEqual(coffeeGuide.overlay_buttons[0].actions[0].args.target, 'pad_8');
assert.strictEqual(coffeeSummary.buttons.find(button => button.label_center === 'New brew').actions[0].args.target, 'pad_4');
assert.strictEqual(coffeeSummary.overlay_buttons[0].actions[0].op, 'brew.save.retry');
const primary = coffeeGuide.buttons.find(button => button.actions && button.actions[0].op === 'brew.advance');
assert.strictEqual(primary.col, coffeeGuide.overlay_buttons[0].col);
assert.strictEqual(primary.row, coffeeGuide.overlay_buttons[0].row);
assert.strictEqual(primary.btn_state, '[pad:primary_state]');
assert.strictEqual(coffeeGuide.overlay_buttons[0].btn_state, '[expr:[pad:brew_finished]?"enabled":"hidden"]');
const coffeePalette = coffeeWorkflow.provision.components['named-colors'];
context.recipeValidatePalette(coffeePalette);
function checkRecipeColors(value) {
    if (typeof value === 'string') {
        for (const match of value.matchAll(/\[color:([^\]]+)\]/g)) {
            assert(Object.prototype.hasOwnProperty.call(coffeePalette, match[1]), 'Missing recipe color ' + match[1]);
        }
    } else if (value && typeof value === 'object') {
        Object.values(value).forEach(checkRecipeColors);
    }
}
coffeeWorkflow.pads.forEach(checkRecipeColors);
const recipeOperations = [];
function collectOperations(value) {
    if (!value || typeof value !== 'object') return;
    if (value.op && value.args) recipeOperations.push(value);
    Object.values(value).forEach(collectOperations);
}
catalog.recipes.forEach(recipe => {
    const parameters = Object.fromEntries((recipe.parameters || []).map(parameter => [parameter.id, parameter.default]));
    parameters.target_pad = 'pad_1';
    collectOperations(context.recipeExpand(recipe, parameters));
});
assert(recipeOperations.length > 0);
const actionBinary = process.env.ACTION_CATALOG_BINARY || path.resolve('build/host-tests/tests/test_action_parse');
execFileSync(actionBinary, ['--validate-operations', JSON.stringify(recipeOperations)]);
for (const recipeCatalog of [catalog, coffeeCatalog]) {
    execFileSync(actionBinary, ['--validate-recipe-catalog', JSON.stringify(recipeCatalog)]);
}
for (const [invalidJson, error] of [
    ['{"schema":1,"recipes":[}', 'InvalidInput'],
    ['{"schema":1,"catalog_version":"deep","recipes":[],"extra":' + '['.repeat(16) + '0' + ']'.repeat(16) + '}', 'TooDeep'],
]) {
    assert.throws(() => execFileSync(actionBinary, ['--validate-recipe-catalog', invalidJson], { stdio: 'pipe' }),
        failure => failure.stderr.toString().includes(error));
}
assert.strictEqual(catalog.recipes.length, 3);
assert.strictEqual(catalog.recipes[0].id, 'pomodoro');
context.deviceInfoCache = { has_display: true, has_audio: false };
assert.strictEqual(context.recipeSupports(catalog.recipes[0]), false);
context.deviceInfoCache.has_audio = true;
assert.strictEqual(context.recipeSupports(catalog.recipes[0]), true);
assert.strictEqual(catalog.recipes[0].layout.buttons.length, 1);
assert.strictEqual(catalog.recipes[0].layout.flow, 'row');
assert.strictEqual(catalog.recipes[0].layout.buttons[0].size, 'M');
assert.strictEqual(catalog.recipes[0].layout.buttons[0].shape, 'wide');
assert.strictEqual(catalog.recipes[0].layout.buttons[0].label_center, '[expr:duration([timer:1],"s")]');
assert.deepStrictEqual(JSON.parse(JSON.stringify(catalog.recipes[0].layout.buttons[0].icon)),
    { catalog_id: 'material-symbols:timer', kind: 'mono' });
assert.strictEqual(catalog.recipes[0].layout.buttons[0].icon_scale_pct, 50);
assert.strictEqual(catalog.recipes[0].layout.buttons[0].icon_position, 'left');
assert.strictEqual(catalog.recipes[0].layout.buttons[0].actions[0].op, 'timer.toggle_down');
assert.strictEqual(catalog.recipes[0].layout.buttons[0].lp_actions[0].op, 'timer.reset');
assert.strictEqual(catalog.recipes[0].provision.components.timers['1'].expire_actions[0].op, 'audio.alert.tone');
assert.strictEqual(catalog.recipes[0].provision.components.timers['1'].expire_actions[0].args.pattern, '880:200;0:100;880:200');
assert.strictEqual(catalog.recipes[0].provision.components.timers['1'].expire_actions[1].args.message, 'Focus session complete');

const energyRecipe = catalog.recipes.find(recipe => recipe.id === 'home-energy');
const energy = context.recipeExpand(energyRecipe, {
    grid_power: '[ha:sensor.grid]', solar_power: '[ha:sensor.solar]',
    grid_history_entity: 'sensor.grid_history', solar_history_entity: 'sensor.solar_history',
    home_history_entity: 'sensor.home_history',
});
assert.strictEqual(energy.provision.pad.bindings.grid, '[ha:sensor.grid]');
assert.strictEqual(energy.provision.pad.bindings.solar, '[ha:sensor.solar]');
assert.strictEqual(energy.layout.buttons[4].widget_type, 'sparkline');
assert.strictEqual(energy.layout.buttons[4].widget_sparkline_ha_entity_3, 'sensor.home_history');
assert.strictEqual(energy.provision.pad.bindings.home, '[expr:[ha:sensor.grid] + [ha:sensor.solar]]');
assert.strictEqual(energyRecipe.parameters[0].description, 'Home Assistant entity for imported and exported grid power in kW.');
assert.strictEqual(context.recipeImpactSummary(energyRecipe), 'Adds 5 buttons | needs a 3x4 free area | adds 3 named bindings');
const clockRecipe = catalog.recipes.find(recipe => recipe.id === 'alarm-clock');
assert.strictEqual(clockRecipe.layout.buttons[0].fg_color, '333333');
assert.strictEqual(clockRecipe.layout.buttons[2].actions[0].op, 'dialog.confirm');
assert.strictEqual(clockRecipe.layout.buttons[2].actions[0].args.message, 'Dismiss the alarm?');
assert.strictEqual(clockRecipe.layout.buttons[2].label_bottom, 'Dismiss alarm');
assert.strictEqual(clockRecipe.provision.components.alarms['1'].enabled, false);
assert.strictEqual(clockRecipe.provision.components.alarms['1'].hour, undefined);
assert.strictEqual(context.recipeExpand(clockRecipe, { target_pad: 'pad_12' }).provision.components.alarms['1'].on_ring[1].args.target, 'pad_12');
assert.strictEqual(clockRecipe.post_install.links[0].fragment, 'alarm-schedule');
assert.strictEqual(clockRecipe.fonts[0].name, 'dseg7-classic');
assert.strictEqual(clockRecipe.layout.buttons[1].label_center_style, 'font:dseg7-classic;font_size:96');
context.deviceInfoCache = { has_alarm: true, has_audio: true, has_sound_player: true, has_ttf_fonts: true };
assert.strictEqual(context.recipeSupports(clockRecipe), true);
context.deviceInfoCache.has_ttf_fonts = false;
assert.strictEqual(context.recipeSupports(clockRecipe), false);
context.deviceInfoCache.has_ttf_fonts = true;
context.deviceInfoCache.has_alarm = false;
assert.strictEqual(context.recipeSupports(clockRecipe), false);
context.deviceInfoCache.has_alarm = true;
context.deviceInfoCache.has_sound_player = false;
assert.strictEqual(context.recipeSupports(clockRecipe), false);
assert.strictEqual(context.recipePlacementSummary([
    { col: 1, row: 2, col_span: 3, row_span: 2 }, { col: 4, row: 5, col_span: 1, row_span: 1 },
]), 'Adds 2 buttons in columns 2-5, rows 3-6.');

const adaptive = context.recipeResolveLayout({
    flow: 'row',
    buttons: [{ size: 'M', shape: 'square' }, { size: 'L', shape: 'very_tall' }],
}, { cols: 4, rows: 8, buttons: [] }, 0, 0, { button_w: 150, button_h: 100, gap: 0 });
assert.deepStrictEqual(JSON.parse(JSON.stringify(adaptive.map(function (button) {
    return { col: button.col, row: button.row, col_span: button.col_span, row_span: button.row_span };
}))), [
    { col: 0, row: 0, col_span: 2, row_span: 3 },
    { col: 2, row: 0, col_span: 1, row_span: 5 },
]);

const edgeAnchored = context.recipeResolveLayout({
    flow: 'row', buttons: [{ size: 'M', shape: 'wide' }],
}, { cols: 6, rows: 8, buttons: [] }, 5, 7, { button_w: 100, button_h: 100, gap: 0 });
assert.deepStrictEqual(JSON.parse(JSON.stringify(edgeAnchored.map(function (button) {
    return { col: button.col, row: button.row, col_span: button.col_span, row_span: button.row_span };
}))), [
    { col: 5, row: 7, col_span: 1, row_span: 1 },
]);

const naturallyWide = context.recipeResolveLayout({
    flow: 'row', buttons: [{ size: 'M', shape: 'wide' }],
}, { cols: 2, rows: 6, buttons: [] }, 0, 2, { button_w: 150, button_h: 90, gap: 0 });
assert.deepStrictEqual(JSON.parse(JSON.stringify(naturallyWide.map(function (button) {
    return { col: button.col, row: button.row, col_span: button.col_span, row_span: button.row_span };
}))), [
    { col: 0, row: 2, col_span: 1, row_span: 1 },
]);

const oneButtonLayout = {
    buttons: [{ col_offset: 0, row_offset: 0, label_center: 'Recipe' }],
};
assert.deepStrictEqual(JSON.parse(JSON.stringify(context.recipeFindPlacement(
    oneButtonLayout,
    { cols: 2, rows: 1, buttons: [{ col: 0, row: 0, col_span: 1, row_span: 1 }] },
    { button_w: 100, button_h: 100, gap: 0 }
))), { col: 1, row: 0 });

assert.deepStrictEqual(JSON.parse(JSON.stringify(context.recipeDeepMerge(
    { appearance: { color: '#000000', labels: ['old'] }, enabled: true },
    { appearance: { labels: ['new'], border: 2 }, delay_ms: 300 }
))), {
    appearance: { color: '#000000', labels: ['new'], border: 2 }, enabled: true, delay_ms: 300,
});
assert.deepStrictEqual(JSON.parse(JSON.stringify(context.recipeMergeBindings(
    { grid: '[ha:sensor.grid]' }, { grid: '[ha:sensor.grid]', solar: '[ha:sensor.solar]' }
))), { grid: '[ha:sensor.grid]', solar: '[ha:sensor.solar]' });
assert.throws(
    () => context.recipeMergeBindings({ grid: '[ha:sensor.old]' }, { grid: '[ha:sensor.new]' }),
    /grid.*different value/
);

assert.throws(
    () => context.recipeLoadCatalogJson('{"schema":1,"catalog_version":"x","recipes":[{"id":"bad","name":"Bad","description":"Bad"}]}'),
    /layout.buttons/
);
assert.throws(
    () => context.recipeLoadCatalogJson('{"schema":2,"catalog_version":"x","recipes":[]}'),
    /schema/
);
assert.throws(
    () => context.recipeLoadCatalogJson('{"schema":1,"catalog_version":"x","recipes":[{"id":"bad","name":"Bad","description":"Bad","parameters":[{"id":"value","label":"Value","description":1,"type":"string","default":"x"}],"layout":{"buttons":[{"col_offset":0,"row_offset":0}]}}]}'),
    /parameter/
);

const alarmRecipe = {
    id: 'alarm-clock', name: 'Alarm Clock', description: 'Clock with alarm controls.',
    requires: ['display', 'alarm', 'sound_player'],
    confirmation: 'Replace Alarm 1 actions and disable its schedule?',
    post_install: { message: 'Configure your alarm.', links: [{ label: 'Open alarm schedule', fragment: 'alarm-schedule' }] },
    layout: { buttons: [{ col_offset: 0, row_offset: 0 }] },
    provision: { components: { alarms: { '1': { enabled: false, on_ring: [{ op: 'screen.open', args: { target: '${target_pad}' } }] } } } },
};
const alarmCatalog = { schema: 1, catalog_version: 'test', recipes: [alarmRecipe] };
assert.doesNotThrow(() => context.recipeLoadCatalogJson(JSON.stringify(alarmCatalog)));
alarmRecipe.layout.buttons[0].col_offset = 9;
alarmRecipe.layout.buttons[0].row_offset = 9;
assert.doesNotThrow(() => context.recipeLoadCatalogJson(JSON.stringify(alarmCatalog)));
alarmRecipe.layout.buttons[0].col_offset = 10;
assert.throws(() => context.recipeLoadCatalogJson(JSON.stringify(alarmCatalog)), /10x10/);
alarmRecipe.layout.buttons[0].col_offset = 0;
alarmRecipe.layout.buttons[0].row_offset = 0;
assert.strictEqual(context.recipeExpand(alarmRecipe, { target_pad: 'pad_7' }).provision.components.alarms['1'].on_ring[0].args.target, 'pad_7');
alarmRecipe.parameters = [{ id: 'target_pad', label: 'Target', type: 'string', default: 'pad_1' }];
assert.throws(() => context.recipeLoadCatalogJson(JSON.stringify(alarmCatalog)), /reserved/);
delete alarmRecipe.parameters;
alarmRecipe.post_install.links[0].fragment = 'javascript:alert(1)';
assert.throws(() => context.recipeLoadCatalogJson(JSON.stringify(alarmCatalog)), /fragment links/);
alarmRecipe.post_install.links[0].fragment = 'alarm-schedule';
alarmRecipe.confirmation = '';
assert.throws(() => context.recipeLoadCatalogJson(JSON.stringify(alarmCatalog)), /confirmation/);
alarmRecipe.confirmation = 'Install?';
for (const fonts of [{}, [{ name: 123, url: 'https://example.org/font.ttf' }], [{ name: 'Bad Name', url: 'https://example.org/font.ttf' }],
    [{ name: 'digital', url: 'http://example.org/font.ttf' }],
    [{ name: 'digital', url: 'not-a-url' }],
    [{ name: 'digital', url: 'https://example.org/font.ttf' }, { name: 'digital', url: 'https://example.org/other.ttf' }]]) {
    alarmRecipe.fonts = fonts;
    assert.throws(() => context.recipeLoadCatalogJson(JSON.stringify(alarmCatalog)), /font/i);
}
delete alarmRecipe.fonts;

context.deviceInfoCache = { max_grid_cols: 4, max_grid_rows: 4 };
context.padGetButtonSizes = async function () { return { button_w: 100, button_h: 100, gap: 0 }; };
context.recipeFindMinimumResize({
    buttons: [{ col_offset: 1, row_offset: 0, label_center: 'Recipe' }],
}, { cols: 1, rows: 1, buttons: [] }).then(function (resize) {
    assert.deepStrictEqual(JSON.parse(JSON.stringify({ cols: resize.cols, rows: resize.rows })), { cols: 2, rows: 1 });
    console.log('portal_recipes: PASS');
}).catch(function (error) {
    console.error(error);
    process.exitCode = 1;
});

async function testInstallation() {
    for (const outcome of ['success', 'cancel', 'pad-failure', 'component-failure', 'component-unavailable', 'unsupported', 'capacity-exceeded', 'invalid-recipe-action', 'invalid-component-action', 'pausable-alarm-action', 'too-many-alarm-actions',
        'font-success', 'font-existing', 'font-list-failure', 'font-download-failure',
        'font-network-failure', 'font-upload-failure', 'font-unsupported', 'font-prepare-failure']) {
        const elements = new Map();
        function element() {
            return { hidden: true, children: [], classList: { add() {} }, appendChild(child) { this.children.push(child); } };
        }
        const writes = [];
        const messages = [];
        const downloads = [];
        let rebootOffers = 0;
        let iconsUploaded = false;
        let uploadedIcons = null;
        const usesFont = outcome.startsWith('font-');
        const success = ['success', 'font-success', 'font-existing'].includes(outcome);
        const fontData = new Blob([new Uint8Array([0, 1, 0, 0])]);
        const install = {
            console, Blob, Set, URL, MAX_ACTIONS: 3,
            actionEditorOperation: id => ({ alarm_hook_allowed: id !== 'delay.wait' }),
            deviceInfoCache: { has_alarm: outcome !== 'unsupported', has_sound_player: true,
                has_ttf_fonts: outcome !== 'font-unsupported', max_pad_buttons: outcome === 'capacity-exceeded' ? 1 : 64 },
            confirm: () => outcome !== 'cancel',
            showMessage: (message) => messages.push(message),
            setPendingReboot: () => { rebootOffers++; },
            padCheckImportedActionFormat: pad => {
                if (outcome === 'invalid-recipe-action' && pad.buttons && pad.buttons.length)
                    throw new Error('Unsupported recipe action');
                if (outcome === 'invalid-component-action' && pad.pad_actions)
                    throw new Error('Unsupported component action');
            },
            padCaptureIconLayout: () => ({}),
            padPreparePageSave: async context => {
                if (outcome === 'font-prepare-failure') throw new Error('Icon preparation failed');
                return context;
            },
            padQueuePreparedPersistence: async prepared => {
                iconsUploaded = true;
                uploadedIcons = JSON.parse(prepared.body).overlay_buttons || [];
                writes.push({ url: '/api/pad?page=' + prepared.page, body: JSON.parse(prepared.body) });
                if (outcome === 'pad-failure') throw new Error('Save failed');
            },
            padQueuePersistence: async context => {
                iconsUploaded = true;
                writes.push({ url: '/api/pad?page=' + context.page, body: JSON.parse(context.body) });
            },
            document: {
                getElementById(id) { if (!elements.has(id)) elements.set(id, element()); return elements.get(id); },
                createElement: element,
            },
            portalFileManagerClient: {
                async listAll(provider, root) {
                    assert.strictEqual(provider, 'fonts');
                    assert.strictEqual(root, '/fonts');
                    if (outcome === 'font-list-failure') throw new Error('Font list unavailable');
                    return outcome === 'font-existing' ? [{ asset_id: 'digital' }] : [];
                },
            },
            async portalFileManagerUpload(provider, path, body) {
                assert.strictEqual(provider, 'fonts');
                assert.strictEqual(iconsUploaded, false);
                assert.strictEqual(body, fontData);
                writes.push({ url: '/api/files/fonts/file?path=' + encodeURIComponent(path), body });
                if (outcome === 'font-upload-failure') throw new Error('Unsupported static TrueType file');
                return { success: true };
            },
            fetch: async (url, options) => {
                if (url === 'https://example.org/digital.ttf') {
                    assert.strictEqual(iconsUploaded, false);
                    assert.strictEqual(options.credentials, 'omit');
                    downloads.push(url);
                    if (outcome === 'font-network-failure') throw new Error('Network failure');
                    return { ok: outcome !== 'font-download-failure', status: 404, blob: async () => fontData };
                }
                if (options && options.method === 'POST') {
                    writes.push({ url, body: JSON.parse(options.body) });
                    const failed = outcome === 'pad-failure' && url.startsWith('/api/pad?') ||
                        outcome === 'component-failure' && url.includes('/component/');
                    return { ok: !failed, status: failed ? 503 : 200, json: async () => ({ error: 'Save failed' }) };
                }
                return { ok: outcome !== 'component-unavailable', status: 409,
                    json: async () => ({ action_format_version: 1, lateness_minutes: 360, '1': { enabled: true, hour: 8, minute: 30, weekdays: 62, snooze_minutes: 9, on_stop: [] } }) };
            },
        };
        install.window = install;
        vm.createContext(install);
        vm.runInContext(fs.readFileSync('src/app/web/portal_recipes.js', 'utf8') + '\nthis.state = recipeState;', install);
        const loadPad = install.recipeLoadPad;
        install.recipeLoadPad = async () => {};
        install.state.selected = JSON.parse(JSON.stringify(alarmCatalog.recipes[0]));
        install.state.selected.confirmation = 'Replace Alarm 1 actions and disable its schedule?';
        if (outcome === 'pausable-alarm-action')
            install.state.selected.provision.components.alarms['1'].on_ring[0].op = 'delay.wait';
        if (outcome === 'too-many-alarm-actions')
            install.state.selected.provision.components.alarms['1'].on_ring =
                Array(4).fill({ op: 'screen.open', args: { target: 'pad_1' } });
        if (usesFont) install.state.selected.fonts = [{ name: 'digital', url: 'https://example.org/digital.ttf' }];
        install.state.pad = { page: 6, cols: 2, rows: 2, buttons: [],
            overlay_buttons: [{ col: 0, row: 0, icon: { source_id: 's_000000000000000000000001',
                catalog_id: 'noto:house', kind: 'color' } }] };
        install.state.placement = { col: 0, row: 0 };
        install.state.buttonSizes = { button_w: 100, button_h: 100, gap: 0 };
        await Promise.all([install.recipeInstall(), install.recipeInstall()]);
        assert.strictEqual(rebootOffers, outcome === 'font-success' ? 1 : 0, outcome);
        assert.strictEqual(install.state.installing, false);
        const configWrites = writes.filter(write => !write.url.startsWith('/api/files/fonts/'));
        if (outcome === 'capacity-exceeded') {
            assert.strictEqual(configWrites.length, 0);
            assert.strictEqual(iconsUploaded, false);
            assert(messages.some(message => message.includes('combined Main and Overlay button limit')));
            continue;
        }
        if (outcome === 'cancel' || outcome === 'unsupported' || outcome === 'component-unavailable' ||
            outcome === 'invalid-recipe-action' || outcome === 'invalid-component-action' ||
            outcome === 'pausable-alarm-action' || outcome === 'too-many-alarm-actions' || usesFont && !success) {
            assert.strictEqual(configWrites.length, 0);
            assert.strictEqual(iconsUploaded, false);
            if (outcome === 'invalid-recipe-action')
                assert(messages.some(message => message.includes('Unsupported recipe action')));
            if (outcome === 'invalid-component-action')
                assert(messages.some(message => message.includes('Unsupported component action')));
            if (outcome === 'pausable-alarm-action')
                assert(messages.some(message => message.includes('Alarm hooks cannot use pausable operations')));
            if (outcome === 'too-many-alarm-actions')
                assert(messages.some(message => message.includes('too many actions')));
        } else {
            assert.strictEqual(configWrites[0].url, '/api/pad?page=6');
            assert.strictEqual(configWrites[0].body.action_format_version, 1);
            assert.strictEqual(configWrites.length, outcome === 'pad-failure' ? 1 : 2);
            assert.deepStrictEqual(configWrites[0].body.overlay_buttons, [
                { col: 0, row: 0, icon: { source_id: 's_000000000000000000000001', catalog_id: 'noto:house', kind: 'color' } },
            ]);
            assert(uploadedIcons.some(button => button.icon.source_id === 's_000000000000000000000001'));
        }
        if (outcome === 'font-existing') {
            assert.strictEqual(downloads.length, 0);
            assert.strictEqual(writes.length, 2);
        }
        if (outcome === 'font-success') {
            assert.strictEqual(downloads.length, 1);
            assert.strictEqual(writes[0].url, '/api/files/fonts/file?path=%2Ffonts%2Fdigital.ttf');
        }
        if (outcome === 'font-prepare-failure') assert.strictEqual(downloads.length, 0);
        if (success) {
            assert.strictEqual(configWrites[1].body.action_format_version, 1);
            assert.strictEqual(configWrites[1].body['1'].enabled, false);
            assert.strictEqual(configWrites[1].body['1'].hour, 8);
            assert.strictEqual(configWrites[1].body['1'].on_ring[0].args.target, 'pad_6');
            assert.strictEqual(install.state.installationComplete, true);
            assert.strictEqual(elements.get('recipe-followup').hidden, false);
            assert.strictEqual(elements.get('recipe-followup-links').children[0].href, '#alarm-schedule');
            let resolveSlow;
            install.fetch = async url => {
                if (url === '/api/pad?page=0') return await new Promise(resolve => { resolveSlow = resolve; });
                return { ok:true, json:async () => ({cols:2,rows:2,buttons:[]}) };
            };
            install.padGetButtonSizes = async () => ({button_w:100,button_h:100,gap:0});
            install.recipeRenderPlacement = () => {};
            const select = install.document.getElementById('recipe-pad-select');
            select.value = '0';
            const slowLoad = loadPad();
            select.value = '7';
            await loadPad();
            resolveSlow({ok:true,json:async () => ({cols:3,rows:3,buttons:[]})});
            await slowLoad;
            assert.strictEqual(install.state.pad.page, 7);
            assert.strictEqual(install.state.pad.cols, 2);
            assert.strictEqual(elements.get('recipe-followup').hidden, true);
        } else {
            assert.notStrictEqual(install.state.installationComplete, true);
            assert(!messages.some(message => message.endsWith(' installed')));
            if (outcome === 'component-failure') assert(messages.some(message => message.includes('pad was saved')));
        }
    }
    console.log('recipe installation: PASS (font download/upload, reuse, capability gating, failures, and existing flows)');
}
testInstallation().catch(error => { console.error(error); process.exitCode = 1; });

const fullRecipe = {
    id: 'linked-pads', name: 'Linked pads', description: 'A complete two-pad workflow.', mode: 'full',
    device_classes: ['example-device'],
    pads: [
        { id: 'overview', config: {
            action_format_version: 1, name: 'Overview', layout: 'grid', cols: 2, rows: 2,
            row_heights_px: [40, 0], bg_color: '[color:accent]', button_shadow: 'disabled',
            bindings: { caption: 'Example' },
            buttons: [{ col: 0, row: 0, label_center: '[pad:caption]',
                actions: [{ op: 'screen.open', args: { target: '${pad_details}' } }] }],
            overlay_buttons: [{ col: 0, row: 0, label_center: 'Overlay' }],
        } },
        { id: 'details', config: {
            action_format_version: 1, name: 'Details', layout: 'grid', cols: 1, rows: 1,
            buttons: [{ col: 0, row: 0,
                actions: [{ op: 'screen.open', args: { target: '${pad_overview}' } }] }],
        } },
    ],
    provision: { components: { 'named-colors': { accent: '#123456' } } },
};

function validateFull(recipe) {
    return context.recipeValidateCatalog({ schema: 1, catalog_version: 'full', recipes: [recipe] });
}
assert.doesNotThrow(() => validateFull(fullRecipe));
assert.doesNotThrow(() => validateFull({ ...fullRecipe, device_classes: ['SCALE', 'MACROPAD'] }));
for (const mutate of [
    recipe => { recipe.layout = { buttons: [] }; },
    recipe => { recipe.mode = 'other'; },
    recipe => { recipe.pads[1].id = 'overview'; },
    recipe => { recipe.pads[0].config.buttons.push({ col: 0, row: 0 }); },
    recipe => { recipe.pads[0].config.buttons[0].col_span = 3; },
    recipe => { recipe.pads[0].config.buttons[0].row_span = 0; },
    recipe => { recipe.pads[0].config.cols = 1.5; },
    recipe => { recipe.provision.pad = { bindings: {} }; },
    recipe => { recipe.parameters = [{ id: 'pad_details', label: 'Details', type: 'string', default: 'pad_0' }]; },
]) {
    const invalid = JSON.parse(JSON.stringify(fullRecipe));
    mutate(invalid);
    assert.throws(() => validateFull(invalid));
}
context.deviceInfoCache = { device_class_slug: 'example-device', max_pads: 8, max_grid_cols: 4, max_grid_rows: 8 };
context.padCheckImportedActionFormat = () => {};
assert.strictEqual(context.recipeSupports(fullRecipe), true);
context.deviceInfoCache.device_class_slug = 'different-device';
assert.strictEqual(context.recipeSupports(fullRecipe), false);
context.deviceInfoCache.device_class_slug = 'example-device';
assert.throws(() => context.recipeResolveFullRecipe(fullRecipe, { overview: 5, details: 5 }, {}), /distinct/);
assert.throws(() => context.recipeResolveFullRecipe(fullRecipe, { overview: 5, details: 8 }, {}), /distinct/);
assert.throws(() => context.recipeResolveFullRecipe(fullRecipe, { overview: 5 }, {}), /distinct/);
const relocated = context.recipeResolveFullRecipe(fullRecipe, { overview: 5, details: 7 }, {});
assert.strictEqual(relocated.pads[0].config.buttons[0].actions[0].args.target, 'pad_7');
assert.strictEqual(relocated.pads[1].config.buttons[0].actions[0].args.target, 'pad_5');
const unknownLink = JSON.parse(JSON.stringify(fullRecipe));
unknownLink.pads[0].config.buttons[0].actions[0].args.target = '${pad_unknown}';
assert.throws(() => context.recipeResolveFullRecipe(unknownLink, { overview: 5, details: 7 }, {}), /Unknown parameter/);
context.deviceInfoCache.max_grid_rows = 1;
assert.throws(() => context.recipeResolveFullRecipe(fullRecipe, { overview: 5, details: 7 }, {}), /fixed grid/);
context.deviceInfoCache.max_grid_rows = 8;
context.deviceInfoCache.max_pad_buttons = 1;
assert.throws(() => context.recipeResolveFullRecipe(fullRecipe, { overview: 5, details: 7 }, {}), /combined/);

async function testFullInstallation() {
    for (const outcome of ['success', 'cancel', 'pad-failure', 'component-failure', 'palette-capacity', 'invalid-action']) {
        const elements = new Map();
        const getElement = id => {
            if (!elements.has(id)) elements.set(id, {
                hidden: true, value: '', children: [], classList: { add() {} },
                appendChild(child) { this.children.push(child); },
            });
            return elements.get(id);
        };
        const writes = [];
        const messages = [];
        const prompts = [];
        const savedPads = new Map([[5, { old_setting: true, buttons: [{ col: 1, row: 1 }] }]]);
        let palette = { accent: '#FFFFFF', unrelated: '#ABCDEF' };
        if (outcome === 'palette-capacity') {
            palette = Object.fromEntries(Array.from({ length: 32 }, (_, i) => ['color_' + i, '#FFFFFF']));
        }
        let fail = true;
        const install = {
            console, Blob, Set, URL, MAX_ACTIONS: 3,
            deviceInfoCache: { device_class_slug: 'example-device', max_pads: 8, max_grid_cols: 4, max_grid_rows: 8 },
            confirm: message => { prompts.push(message); return outcome !== 'cancel'; },
            showMessage: message => messages.push(message),
            document: { getElementById: getElement, createElement: () => ({ classList: { add() {} } }) },
            padCaptureIconLayout: () => ({}),
            padCheckImportedActionFormat: () => {
                if (outcome === 'invalid-action') throw new Error('Unsupported operation');
            },
            padPreparePageSave: async context => context,
            padQueuePreparedPersistence: async prepared => {
                writes.push('pad_' + prepared.page);
                if (outcome === 'pad-failure' && fail && prepared.page === 7) throw new Error('Disconnected');
                savedPads.set(prepared.page, JSON.parse(prepared.body));
            },
            fetch: async (url, options) => {
                assert.strictEqual(url, '/api/component/named-colors/config');
                if (!options) return { ok: true, json: async () => ({ ...palette }) };
                writes.push('palette');
                if (outcome === 'component-failure') return { ok: false, status: 503 };
                palette = JSON.parse(options.body);
                return { ok: true };
            },
        };
        install.window = install;
        vm.createContext(install);
        vm.runInContext(fs.readFileSync('src/app/web/portal_recipes.js', 'utf8') + '\nthis.state = recipeState;', install);
        install.state.selected = JSON.parse(JSON.stringify(fullRecipe));
        getElement('recipe-destination-overview').value = '5';
        getElement('recipe-destination-details').value = '7';
        await Promise.all([install.recipeInstall(), install.recipeInstall()]);
        assert.strictEqual(install.state.installing, false);
        assert.strictEqual(getElement('recipe-inputs').disabled, false);
        if (['cancel', 'palette-capacity', 'invalid-action'].includes(outcome)) {
            assert.strictEqual(writes.length, 0);
            assert.strictEqual(install.state.installationComplete, false);
            if (outcome === 'palette-capacity') assert(messages.some(message => message.includes('at most 32')));
            continue;
        }
        assert(prompts[0].includes('Pad 6') && prompts[0].includes('Pad 8'));
        assert(prompts[0].includes('accent: #FFFFFF -> #123456'));
        if (outcome === 'component-failure') {
            assert.deepStrictEqual(writes, ['palette']);
            assert(messages.some(message => message.includes('Configuring named-colors')));
            assert.strictEqual(install.state.installationComplete, false);
            continue;
        }
        assert.strictEqual(savedPads.get(5).old_setting, undefined);
        assert.deepStrictEqual(savedPads.get(5), JSON.parse(JSON.stringify(relocated.pads[0].config)));
        assert.strictEqual(palette.unrelated, '#ABCDEF');
        assert.strictEqual(palette.accent, '#123456');
        if (outcome === 'pad-failure') {
            assert.strictEqual(install.state.installationComplete, false);
            assert(messages.some(message => message.includes('Saving Pad 8') && message.includes('Completed changes remain')));
            fail = false;
            await install.recipeInstall();
        }
        assert.strictEqual(install.state.installationComplete, true);
        assert.strictEqual(savedPads.get(5).buttons.length, 1);
        assert.strictEqual(savedPads.get(5).overlay_buttons.length, 1);
        assert.strictEqual(savedPads.get(7).buttons[0].actions[0].args.target, 'pad_5');
        assert.strictEqual(install.state.installedPadPage, 5);
        const select = getElement('recipe-installed-pad-select');
        assert.deepStrictEqual(select.children.slice(-2).map(option => option.value), ['5', '7']);
        select.value = '7';
        select.onchange();
        assert.strictEqual(install.state.installedPadPage, 7);
    }
    console.log('full recipe installation: PASS (replacement, relocation, layers, palette, failure, and reapplication)');
}
testFullInstallation().catch(error => { console.error(error); process.exitCode = 1; });

async function testCoffeeInstallation() {
    const destinations = { home: 10, chooser: 4, guide: 6, summary: 8, settings: 12 };
    for (const [fontInstalled, typographyMatches] of [[false, true], [true, false], [true, true]]) {
        const elements = new Map();
        const element = () => ({
            hidden: true, value: '', children: [], classList: { add() {} },
            appendChild(child) { this.children.push(child); },
            append(...children) { this.children.push(...children); },
            prepend(child) { this.children.unshift(child); },
        });
        const getElement = id => {
            if (!elements.has(id)) elements.set(id, element());
            return elements.get(id);
        };
        const events = [];
        const savedPads = new Map();
        const components = {
            fonts: { default_font: typographyMatches ? 'atkinsonhyperlegiblenext' : '@builtin',
                base_text_size: typographyMatches ? 26 : 18, fg_color: '#123456' },
            'pad-defaults': { button_spacing_px: 12, pad_inset_top_px: 20, fg_color: '#123456' },
            'named-colors': { unrelated: '#ABCDEF' },
        };
        const install = {
            console, Blob, Set, URL, MAX_ACTIONS: 3,
            deviceInfoCache: { device_class_slug: 'SCALE', has_display: true, has_ttf_fonts: true,
                max_pads: 16, max_grid_cols: 4, max_grid_rows: 8, max_pad_buttons: 64 },
            confirm: () => true,
            showMessage: message => events.push(message),
            setPendingReboot: () => events.push('reboot-offer'),
            document: { getElementById: getElement, createElement: element },
            padCaptureIconLayout: () => ({}),
            padCheckImportedActionFormat: () => {},
            padPreparePageSave: async prepared => prepared,
            padQueuePreparedPersistence: async prepared => {
                events.push('pad:' + prepared.page);
                savedPads.set(prepared.page, JSON.parse(prepared.body));
            },
            portalFileManagerClient: {
                async listAll(provider, root) {
                    assert.strictEqual(provider, 'fonts');
                    assert.strictEqual(root, '/fonts');
                    return fontInstalled ? [{ asset_id: 'atkinsonhyperlegiblenext' }] : [];
                },
            },
            async portalFileManagerUpload(provider, path, body) {
                assert.strictEqual(provider, 'fonts');
                assert.strictEqual(path, '/fonts/atkinsonhyperlegiblenext.ttf');
                assert(body instanceof Blob);
                events.push('upload');
                return { success: true };
            },
            fetch: async (url, options) => {
                if (url === coffeeWorkflow.fonts[0].url) {
                    assert.strictEqual(options.credentials, 'omit');
                    events.push('download');
                    return { ok: true, blob: async () => new Blob(['font fixture']) };
                }
                const match = /^\/api\/component\/(fonts|pad-defaults|named-colors)\/config$/.exec(url);
                assert(match, 'Unexpected recipe request: ' + url);
                const id = match[1];
                if (!options) return { ok: true, json: async () => ({ ...components[id] }) };
                assert.strictEqual(options.method, 'POST');
                events.push('component:' + id);
                components[id] = JSON.parse(options.body);
                return { ok: true };
            },
        };
        install.window = install;
        vm.createContext(install);
        vm.runInContext(fs.readFileSync('src/app/web/portal_recipes.js', 'utf8') + '\nthis.state = recipeState;', install);
        install.state.selected = JSON.parse(JSON.stringify(coffeeCatalog.recipes[0]));
        install.recipeRenderFullDestinations(install.state.selected);
        const selects = getElement('recipe-full-destinations').children.map(group => group.children[1]);
        assert.deepStrictEqual(selects.map(select => select.value), ['0', '1', '2', '3', '4']);
        install.deviceInfoCache.max_pads = 4;
        install.recipeRenderFullDestinations(install.state.selected);
        assert.strictEqual(getElement('recipe-full-destinations').children.slice(-1)[0].children[1].value, '');
        install.deviceInfoCache.max_pads = 16;
        for (const [id, page] of Object.entries(destinations)) getElement('recipe-destination-' + id).value = String(page);
        await install.recipeInstall();
        assert(install.state.installationComplete, events.join('\n'));
        assert.strictEqual(events.filter(event => event === 'reboot-offer').length,
            !fontInstalled || !typographyMatches ? 1 : 0);
        assert.strictEqual(savedPads.size, 5);
        for (const entry of coffeeWorkflow.pads) {
            assert.deepStrictEqual(savedPads.get(destinations[entry.id]), JSON.parse(JSON.stringify(entry.config)));
        }
        assert.deepStrictEqual(events.filter(event => /^(download|upload|component:|pad:)/.test(event)), [
            ...(fontInstalled ? [] : ['download', 'upload']),
            'component:fonts', 'component:pad-defaults', 'component:named-colors',
            'pad:10', 'pad:4', 'pad:6', 'pad:8', 'pad:12',
        ]);
        assert.strictEqual(components.fonts.default_font, coffeeWorkflow.fonts[0].name);
        assert.strictEqual(components.fonts.base_text_size, 26);
        assert.strictEqual(components.fonts.fg_color, '#123456');
        assert.strictEqual(components['pad-defaults'].button_spacing_px, 6);
        assert.strictEqual(components['pad-defaults'].pad_inset_top_px, 0);
        assert.strictEqual(components['named-colors'].unrelated, '#ABCDEF');
        assert.strictEqual(components['named-colors']['coffee-hero'], '#7E633A');
        assert.strictEqual(install.state.installedPadPage, destinations.home);
    }
    console.log('coffee recipe installation: PASS (five relocated pads, shared settings, font download/reuse)');
}
testCoffeeInstallation().catch(error => { console.error(error); process.exitCode = 1; });

async function testPagedFontReuse() {
    let calls = 0;
    const paged = {
        console, URLSearchParams, AbortController, setTimeout, clearTimeout,
        fetch: async url => {
            const query = new URL(url, 'http://device');
            assert.strictEqual(query.pathname, '/api/files/fonts/entries');
            calls++;
            return { ok: true, json: async () => query.searchParams.has('cursor')
                ? { entries: [{ asset_id: 'digital' }], next_cursor: null }
                : { entries: Array.from({ length: 100 }, (_, index) => ({ asset_id: 'font-' + index })),
                    next_cursor: 'second-page' } };
        }
    };
    paged.window = paged;
    vm.createContext(paged);
    vm.runInContext(fs.readFileSync('src/app/web/portal_file_manager_client.js', 'utf8'), paged);
    vm.runInContext(fs.readFileSync('src/app/web/portal_recipes.js', 'utf8'), paged);
    assert.strictEqual(await paged.recipeInstallFonts([{ name: 'digital', url: 'https://example.org/digital.ttf' }]), false);
    assert.strictEqual(calls, 2, 'A font on page two is reused without download or upload');
}
testPagedFontReuse().catch(error => { console.error(error); process.exitCode = 1; });
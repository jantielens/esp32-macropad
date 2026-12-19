// portal_pad_editor.js - Pad editor state, initialization, page load/save, and dropdowns
// Part of the ESP32 Macropad configuration portal.
//
// Fragment modules (bundled during minification via portal_pad_editor.js.bundle):
//   portal_pad_blocks.js   - Building block catalog and placement
//   portal_pad_icons.js    - Icon rendering, cell content, utility helpers
//   portal_pad_defaults.js - Pad and button defaults, bindings, color helpers
//   portal_pad_grid.js     - Grid rendering, resize, drag-and-drop
//   portal_pad_dialog.js   - Button edit dialog

// ===== PAD CONFIGURATION =====

const PAD_ACTION_FORMAT_VERSION = 1;

const padState = {
    page: 0,
    rawJson: null,   // Original GET response (for merge-on-save)
    loadError: 'Pad has not loaded. Reload it before saving.',
    loadPending: false,
    appearanceDefaultsReady: false,
    cols: 3,
    rows: 2,
    columnWidthsPx: [],
    rowHeightsPx: [],
    selectedLayer: 'main',
    mainButtons: [],
    overlayButtons: [],
    layerSelections: { main: null, overlay: null },
    get buttons() { return this.selectedLayer === 'overlay' ? this.overlayButtons : this.mainButtons; },
    set buttons(value) {
        if (this.selectedLayer === 'overlay') this.overlayButtons = value;
        else this.mainButtons = value;
    },
    editCol: 0,
    editRow: 0,
    btnClipboard: null,  // Copied button settings (position-independent)
    padClipboard: null,  // Copied pad settings { cols, rows, buttons, name }
    bindings: [],        // Page-level named bindings [{name, value}]
    padActions: [],      // Full-screen pad tap actions
    colorCache: {},      // page → hex[] — colors from visited pads
    buttonDefaults: {},  // Device-level pad and button defaults (loaded from /api/button-defaults)
    templatePad: -1,     // Template pad index (-1 = none)
    templateButtons: [], // Buttons loaded from template pad (for ghost rendering)
    backgroundImagePath: '',
    placingBlock: null,  // Block being placed (from catalog), or null
    dragSource: null,    // {col, row} of button being dragged, or null
};

function padMaxButtons() {
    const limit = Number(deviceInfoCache && deviceInfoCache.max_pad_buttons);
    return Number.isInteger(limit) && limit > 0 ? limit : 64;
}

function padLoadBackgroundImage(path) {
    padState.backgroundImagePath = path || '';
    // @portal-if HAS_IMAGE_LIBRARY
    if (deviceInfoCache && deviceInfoCache.has_image_library === true)
        padLoadLocalImageOptions(padState.backgroundImagePath, false, 'pad-background-image');
    // @portal-endif
}

let padDirty = false;
let padSaveInProgress = false;
let padLoadGeneration = 0;

function padTrackField(axis) {
    return document.getElementById(axis === 'rows' ? 'pad-row-heights' : 'pad-column-widths');
}

function padTrackErrorElement(axis) {
    return document.getElementById(axis === 'rows' ? 'pad-row-heights-error' : 'pad-column-widths-error');
}

function padTrackCount(axis) {
    return axis === 'rows' ? padState.rows : padState.cols;
}

function padTrackStateKey(axis) {
    return axis === 'rows' ? 'rowHeightsPx' : 'columnWidthsPx';
}

function padTrackFormat(values) {
    return (values || []).map((size, index) => Number(size) > 0 ? (index + 1) + ':' + size : '').filter(Boolean).join(', ');
}

function padTrackParse(text, count, axis) {
    const sizes = Array(count).fill(0);
    const label = axis === 'rows' ? 'row' : 'column';
    const value = String(text || '').trim();
    if (!value) return { status: 'valid', sizes, message: '' };

    const entries = value.split(',');
    for (let index = 0; index < entries.length; index++) {
        const entry = entries[index].trim();
        if (!entry) {
            if (index === entries.length - 1) return { status: 'incomplete', sizes, message: 'Finish the last entry as position:size.' };
            return { status: 'invalid', sizes, message: 'Remove the empty entry or add a position:size value.' };
        }
        const colon = entry.indexOf(':');
        if (colon < 0) {
            if (/^\d+$/.test(entry)) return { status: 'incomplete', sizes, message: 'Add a colon and pixel size, for example 3:50.' };
            return { status: 'invalid', sizes, message: 'Use position:size entries, for example 3:50.' };
        }
        if (entry.indexOf(':', colon + 1) >= 0) return { status: 'invalid', sizes, message: 'Use one colon in each position:size entry.' };

        const positionText = entry.slice(0, colon).trim();
        const sizeText = entry.slice(colon + 1).trim();
        if (!positionText || !/^\d+$/.test(positionText)) return { status: 'invalid', sizes, message: 'Positions must be whole numbers starting at 1.' };
        if (!sizeText) return { status: 'incomplete', sizes, message: 'Add a positive pixel size after the colon.' };
        if (!/^\d+$/.test(sizeText)) return { status: 'invalid', sizes, message: 'Sizes must be positive whole pixels.' };

        const position = Number(positionText);
        const size = Number(sizeText);
        if (!Number.isSafeInteger(position) || position < 1 || position > count)
            return { status: 'invalid', sizes, message: 'Choose a ' + label + ' position from 1 to ' + count + '.' };
        if (sizes[position - 1]) return { status: 'invalid', sizes, message: 'Position ' + position + ' is listed more than once.' };
        if (!Number.isSafeInteger(size) || size < 1 || size > 65535)
            return { status: 'invalid', sizes, message: 'Sizes must be between 1 and 65535 pixels.' };
        sizes[position - 1] = size;
    }

    if (sizes.every(size => size > 0))
        return { status: 'invalid', sizes, message: 'Leave at least one ' + label + ' set to Auto.' };
    return { status: 'valid', sizes, message: '' };
}

function padTrackEvaluate() {
    const rowsField = padTrackField('rows');
    const columnsField = padTrackField('columns');
    const rowResult = padTrackParse(rowsField ? rowsField.value : padTrackFormat(padState.rowHeightsPx), padState.rows, 'rows');
    const columnResult = padTrackParse(columnsField ? columnsField.value : padTrackFormat(padState.columnWidthsPx), padState.cols, 'columns');
    const width = Number(deviceInfoCache && deviceInfoCache.display_coord_width) || 0;
    const height = Number(deviceInfoCache && deviceInfoCache.display_coord_height) || 0;
    const gap = typeof padGetEffectiveDefault === 'function'
        ? Number(padGetEffectiveDefault('button_spacing_px')) || 0 : 0;

    if (columnResult.status === 'valid' && width) {
        const available = padGetTrackAvailableSize('columns', width);
        if (!padComputeAxisTrackSizes(padState.cols, available, gap, columnResult.sizes).valid) {
            columnResult.status = 'invalid';
            columnResult.message = 'These widths leave less than one pixel for each Auto column.';
        }
    }
    if (rowResult.status === 'valid' && height) {
        const available = padGetTrackAvailableSize('rows', height);
        if (!padComputeAxisTrackSizes(padState.rows, available, gap, rowResult.sizes).valid) {
            rowResult.status = 'invalid';
            rowResult.message = 'These heights leave less than one pixel for each Auto row.';
        }
    }
    return { rows: rowResult, columns: columnResult,
        valid: rowResult.status === 'valid' && columnResult.status === 'valid' };
}

function padTrackSetError(axis, message) {
    const field = padTrackField(axis);
    const error = padTrackErrorElement(axis);
    if (!field || !error) return;
    if (field.classList) field.classList.toggle('is-invalid', Boolean(message));
    if (field.setAttribute) field.setAttribute('aria-invalid', String(Boolean(message)));
    error.textContent = message || '';
    error.hidden = !message;
}

function padTrackLoad(json) {
    const source = json || {};
    for (const axis of ['rows', 'columns']) {
        const field = padTrackField(axis);
        if (!field) continue;
        const key = axis === 'rows' ? 'row_heights_px' : 'column_widths_px';
        const count = padTrackCount(axis);
        const values = source[key];
        const displayValues = Array.isArray(values) ? values : [];
        const stateValues = Array.from({ length: count }, (_, index) => {
            const number = Number(displayValues[index]);
            return Number.isInteger(number) && number >= 0 && number <= 65535 ? number : (displayValues[index] === undefined ? 0 : 65535);
        });
        padState[padTrackStateKey(axis)] = stateValues;
        field.value = Array.isArray(values)
            ? padTrackFormat(values.map(value => Number(value) > 0 ? value : 0))
            : (values === undefined ? '' : String(values));
        padTrackSetError(axis, '');
    }
    const section = document.getElementById('pad-custom-track-sizes-section');
    if (section) {
        section.open = ['column_widths_px', 'row_heights_px'].some(key => {
            const values = source[key];
            return Array.isArray(values) ? values.some(value => Number(value) > 0) : values !== undefined;
        });
    }
    const evaluated = padTrackEvaluate();
    if (!evaluated.valid) {
        for (const axis of ['rows', 'columns']) {
            const result = evaluated[axis];
            if (result.status !== 'valid') padTrackSetError(axis, result.message);
        }
    }
}

function padTrackInputChanged() {
    const evaluated = padTrackEvaluate();
    if (evaluated.valid) {
        padState.rowHeightsPx = evaluated.rows.sizes;
        padState.columnWidthsPx = evaluated.columns.sizes;
        padTrackSetError('rows', '');
        padTrackSetError('columns', '');
        if (padState.trackValidationError) {
            padState.trackValidationError = false;
            if (typeof padDialogClearValidationError === 'function') padDialogClearValidationError();
        }
        padRenderGrid();
    } else {
        const active = document.activeElement;
        for (const axis of ['rows', 'columns']) {
            if (evaluated[axis].status === 'valid' || padTrackField(axis) === active)
                padTrackSetError(axis, '');
        }
    }
}

function padTrackValidate(showErrors) {
    const evaluated = padTrackEvaluate();
    if (showErrors) {
        for (const axis of ['rows', 'columns']) {
            const result = evaluated[axis];
            padTrackSetError(axis, result.status === 'valid' ? '' : result.message);
        }
    }
    return evaluated;
}

function padTrackGridCountChanged(axis, previousCount, nextCount) {
    const field = padTrackField(axis);
    const key = padTrackStateKey(axis);
    const previous = padState[key].slice(0, previousCount);
    const parsed = field ? padTrackParse(field.value, previousCount, axis) : { status: 'valid', sizes: previous };
    if (parsed.status === 'valid') {
        const next = Array(nextCount).fill(0);
        parsed.sizes.slice(0, nextCount).forEach((size, index) => { next[index] = size; });
        padState[key] = next;
        if (field && nextCount < previousCount) field.value = padTrackFormat(next);
    } else {
        const next = Array(nextCount).fill(0);
        previous.slice(0, nextCount).forEach((size, index) => { next[index] = size; });
        padState[key] = next;
    }
    padTrackInputChanged();
}

function padMarkDirty(event) {
    if (event && event.isTrusted === false) return;
    padDirty = true;
    if (typeof padWorkspace !== 'undefined' && padWorkspace) padWorkspace.revision++;
    padWorkspaceRefresh();
}

function padClearDirty() {
    padDirty = false;
    padWorkspaceRefresh();
}

async function padRequestSave() {
    if (padSaveInProgress) return;
    await portalOperation.run({ title: 'Saving Pad ' + (padState.page + 1) }, async operation => {
        padSaveInProgress = true;
        padWorkspaceRefresh();
        try {
            return await padSavePage({ operation });
        } finally {
            padSaveInProgress = false;
            padWorkspaceRefresh();
        }
    });
}

const DEVICE_CONFIG_FORMAT = 'esp32-macropad-config';
const DEVICE_CONFIG_VERSION = 2;

function padSetImageCapabilityVisibility(info, hideForWidget) {
    const imageFetch = !hideForWidget && info && info.has_image_fetch === true;
    const imageLibrary = !hideForWidget && info && info.has_image_library === true;
    document.getElementById('pad-edit-camera-feed-section').style.display = imageFetch ? '' : 'none';
    document.getElementById('pad-edit-image-section').style.display = imageLibrary ? '' : 'none';
    document.getElementById('pad-edit-background-image-section').style.display =
        imageFetch || imageLibrary ? '' : 'none';
    document.getElementById('pad-edit-bg-image-scale-group').style.display =
        imageFetch || imageLibrary ? '' : 'none';
}

async function padInit() {
    const section = document.getElementById('pad-config-section');
    if (!section) return;
    if (typeof padWorkspaceInit === 'function') padWorkspaceInit();

    // The action-type picker renders from the firmware catalog cached on
    // deviceInfoCache; wait for it before building any action editor markup
    // so the picker is complete and correct on first paint.
    await getDeviceInfo();
    if (document.getElementById('pad-config-section') !== section) return;

    // @portal-if HAS_SOUND_PLAYER
    padSoundListLoading = deviceInfoCache.has_sound_player === true;
    // @portal-endif
    padWidgetEditorsInit(deviceInfoCache, padWorkspaceWidgetSettled);
    padSetImageCapabilityVisibility(deviceInfoCache);
    const backgroundGroup = document.getElementById('pad-background-image-group');
    if (backgroundGroup) backgroundGroup.style.display =
        deviceInfoCache.has_image_library === true ? '' : 'none';
    const backgroundHint = document.getElementById('pad-background-image-hint');
    if (backgroundHint && deviceInfoCache.display_coord_width && deviceInfoCache.display_coord_height)
        backgroundHint.textContent = 'For best results, use a ' +
            deviceInfoCache.display_coord_width + '\u00d7' + deviceInfoCache.display_coord_height + ' image.';
    const aeContainer = document.getElementById('pad-action-editors');
    if (aeContainer) {
        var aeOpts = { showBleHint: true, showKeyHelp: true, operations: true };
        aeContainer.innerHTML =
            '<div class="action-group-heading" id="pad-edit-tap-heading">Tap actions</div>' +
            '<div id="pad-edit-tap-actions"></div>' +
            '<div class="action-group-heading" id="pad-edit-lp-heading">Long-press actions</div>' +
            '<div id="pad-edit-lp-actions"></div>';
        actionEditorListRender('pad-edit-tap-actions', padActionPrefixes('tap'), padDefaultActionLabels('Tap action'),
            { actionOptions: { ...aeOpts, bindingSuggestions: () => padWidgetActionBindings('tap') } });
        actionEditorListRender('pad-edit-lp-actions', padActionPrefixes('lp'), padDefaultActionLabels('Long-press action'),
            { actionOptions: { ...aeOpts, bindingSuggestions: () => padWidgetActionBindings('lp') } });
    }

    const padActionContainer = document.getElementById('pad-level-action-editors');
    if (padActionContainer) {
        actionEditorListRender('pad-level-action-editors', padLevelActionPrefixes(), padDefaultActionLabels('Tap action'),
            { actionOptions: { showBleHint: true, showKeyHelp: true, operations: true } });
    }

    document.getElementById('pad-cols').addEventListener('change', (e) => {
        const previous = padState.cols;
        padState.cols = parseInt(e.target.value);
        padTrackGridCountChanged('columns', previous, padState.cols);
    });
    document.getElementById('pad-rows').addEventListener('change', (e) => {
        const previous = padState.rows;
        padState.rows = parseInt(e.target.value);
        padTrackGridCountChanged('rows', previous, padState.rows);
    });
    for (const axis of ['rows', 'columns']) {
        const field = padTrackField(axis);
        if (!field) continue;
        field.addEventListener('input', padTrackInputChanged);
        field.addEventListener('blur', () => {
            padTrackInputChanged();
            padTrackValidate(true);
        });
    }
    document.getElementById('pad-template-pad').addEventListener('change', async (e) => {
        padState.templatePad = parseInt(e.target.value);
        padMarkDirty();
        await padLoadTemplateButtons();
        padRenderGrid();
    });

    document.getElementById('pad-save-btn').addEventListener('click', padRequestSave);
    document.getElementById('pad-delete-btn').addEventListener('click', padDeletePage);
    document.getElementById('pad-show-btn').addEventListener('click', padShowOnDevice);
    document.getElementById('pad-binding-add').addEventListener('click', padAddBinding);
    var btnDefSaveBtn = document.getElementById('btn-defaults-save-btn');
    if (btnDefSaveBtn) btnDefSaveBtn.addEventListener('click', padSaveButtonDefaults);

    const padFooter = document.getElementById('pad-floating-footer');

    // More menu toggle
    const moreBtn = document.getElementById('pad-more-btn');
    const moreMenu = document.getElementById('pad-more-menu');
    moreBtn.addEventListener('click', (e) => {
        e.stopPropagation();
        moreMenu.style.display = moreMenu.style.display === 'none' ? 'block' : 'none';
    });
    // Close menu when any menu item is clicked
    moreMenu.addEventListener('click', (e) => {
        if (e.target.tagName === 'BUTTON' && !e.target.disabled) moreMenu.style.display = 'none';
    });

    // Dialog buttons
    document.getElementById('pad-edit-copy').addEventListener('click', padDialogCopyBtn);
    document.getElementById('pad-edit-paste').addEventListener('click', padDialogPasteBtn);
    document.getElementById('pad-edit-clear').addEventListener('click', padDialogClear);
    // @portal-if HAS_IMAGE_LIBRARY
    const backgroundSelect = document.getElementById('pad-background-image');
    if (backgroundSelect) backgroundSelect.addEventListener('change', function () {
        padState.backgroundImagePath = backgroundSelect.value;
        padUpdateGridBackground();
        padMarkDirty();
    });
    const backgroundRefresh = document.getElementById('pad-background-image-refresh');
    if (backgroundRefresh) backgroundRefresh.addEventListener('click', function () {
        padLoadLocalImageOptions(padState.backgroundImagePath, true, 'pad-background-image');
        padUpdateGridBackground();
    });
    var imageRefresh = document.getElementById('pad-edit-bg-image-refresh');
    if (imageRefresh) imageRefresh.addEventListener('click', function () {
        padLoadLocalImageOptions(document.getElementById('pad-edit-bg-image-path').value, true);
    });
    // @portal-endif

    // Wire appearance field input listeners for reset-hint visibility (once)
    PAD_APPEARANCE_FIELDS.forEach(function(f) {
        var el = document.getElementById(f.input);
        if (el) el.addEventListener('input', padUpdateResetHints);
    });
    ['pad-edit-track-outline-width', 'pad-edit-track-outline-color'].forEach(function(id) {
        var el = document.getElementById(id);
        if (el) el.addEventListener('input', function() { this.dataset.explicit = '1'; });
    });
    ['pad-edit-fg-color', 'pad-edit-icon-color'].forEach(function(id) {
        var el = document.getElementById(id);
        if (el) el.addEventListener('input', padIconEditorRefresh);
    });

    // Pad-level actions
    document.getElementById('pad-fill-btn').addEventListener('click', padFillWithClipboard);
    document.getElementById('pad-copy-btn').addEventListener('click', padCopyPad);
    document.getElementById('pad-paste-btn').addEventListener('click', padPastePad);
    document.getElementById('pad-export-btn').addEventListener('click', padExportPad);
    document.getElementById('pad-import-btn').addEventListener('click', () => document.getElementById('pad-import-file').click());
    document.getElementById('pad-import-file').addEventListener('change', padImportPad);

    // Device export/import
    document.getElementById('device-export-btn').addEventListener('click', deviceExportConfig);

    document.getElementById('pad-edit-icon-choose').addEventListener('click', padOpenIconPicker);
    document.getElementById('pad-edit-icon-remove').addEventListener('click', function () {
        padIconEditorSetDraft(null);
        padWorkspaceEdit();
    });


    // Block placement cancel + Escape key
    const blockCancelBtn = document.getElementById('pad-block-cancel-btn');
    if (blockCancelBtn) blockCancelBtn.addEventListener('click', padExitPlacementMode);

    // deviceInfoCache is already populated (awaited at the top of padInit).
    if (deviceInfoCache.has_display === true) {
        section.style.display = 'block';
        if (padFooter) padFooter.style.display = '';
        padWorkspaceRefresh();
        // Show pad and button defaults section
        var btnDefSec = document.getElementById('btn-defaults-section');
        if (btnDefSec) btnDefSec.style.display = 'block';
        padPopulateGridDropdowns();
        padPopulateScreenDropdown();
        const requestedPage = Number(sessionStorage.getItem('esp32-macropad.recipe-pad-editor-page'));
        sessionStorage.removeItem('esp32-macropad.recipe-pad-editor-page');
        const initialPage = Number.isInteger(requestedPage) && requestedPage >= 0 &&
            requestedPage < deviceInfoCache.max_pads ? requestedPage : 0;
        padState.page = initialPage;
        // @portal-if HAS_SOUND_PLAYER
        padPopulateSoundDropdown();
        // @portal-endif
        await padLoadInitialPage(initialPage);
    } else {
        const noDisp = document.getElementById('pad-no-display-section');
        if (noDisp) noDisp.style.display = 'block';
    }
}

async function padLoadInitialPage(page) {
    const section = document.getElementById('pad-config-section');
    const blockItems = document.getElementById('pad-block-items');
    if (blockItems) blockItems.textContent = 'Loading building blocks...';
    const defaultsReady = Promise.all([padLoadButtonDefaultsFromDevice(), namedColorsLoad()]);
    await padLoadPage(page, defaultsReady);
    if (document.getElementById('pad-config-section') !== section) return;
    // @portal-if HAS_SOUND_PLAYER
    if (deviceInfoCache.has_sound_player === true) padFetchSoundList();
    // @portal-endif
    padLoadBlockCatalog();
}

// Prefix lists for the fixed action slots. Order is execution order.
function padActionPrefixes(gesture) {
    var base = (gesture === 'lp') ? 'pad-edit-lp-action-' : 'pad-edit-action-';
    var out = [];
    for (var i = 0; i < MAX_ACTIONS; i++) out.push(base + i);
    return out;
}
function padLevelActionPrefixes() {
    var out = [];
    for (var i = 0; i < MAX_ACTIONS; i++) out.push('pad-level-action-' + i);
    return out;
}
function padDefaultActionLabels(base) {
    var out = [];
    for (var i = 0; i < MAX_ACTIONS; i++) out.push(base + ' ' + (i + 1));
    return out;
}

function padLoadLevelActions(actions) {
    if (actions && (!Array.isArray(actions) || actions.length > MAX_ACTIONS))
        throw new Error('Pad action limit exceeded (' + MAX_ACTIONS + ').');
    padState.padActions = (actions || []).map(function(action) {
        if (!action || typeof action !== 'object' || typeof action.op !== 'string')
            throw new Error('Pad actions require supported operation envelopes.');
        return action;
    });
    actionEditorListLoad(padLevelActionPrefixes(), padState.padActions);
    if (typeof padWorkspace !== 'undefined' && padWorkspace) {
        document.querySelectorAll('#pad-level-action-editors .action-list-slot').forEach(group => { group.open = false; });
        padWorkspaceSummaries();
    }
}

function padBuildLevelActions() {
    padState.padActions = actionEditorListBuild(padLevelActionPrefixes());
    return padState.padActions;
}

function padPopulateGridDropdowns() {
    const maxCols = (deviceInfoCache && deviceInfoCache.max_grid_cols) || 8;
    const maxRows = (deviceInfoCache && deviceInfoCache.max_grid_rows) || 8;
    const colSel = document.getElementById('pad-cols');
    const rowSel = document.getElementById('pad-rows');
    if (colSel) {
        colSel.innerHTML = '';
        for (let i = 1; i <= maxCols; i++) {
            const o = document.createElement('option');
            o.value = i; o.textContent = i;
            colSel.appendChild(o);
        }
    }
    if (rowSel) {
        rowSel.innerHTML = '';
        for (let i = 1; i <= maxRows; i++) {
            const o = document.createElement('option');
            o.value = i; o.textContent = i;
            rowSel.appendChild(o);
        }
    }
}

// Populate the template pad dropdown, excluding the current page
function padPopulateTemplateDropdown(currentPage) {
    const sel = document.getElementById('pad-template-pad');
    if (!sel) return;
    const maxPads = (deviceInfoCache && deviceInfoCache.max_pads) || 8;
    sel.innerHTML = '';
    const noneOpt = document.createElement('option');
    noneOpt.value = -1;
    noneOpt.textContent = '(none)';
    sel.appendChild(noneOpt);
    const screens = (deviceInfoCache && deviceInfoCache.available_screens) || [];
    for (let i = 0; i < maxPads; i++) {
        if (i === currentPage) continue;
        const opt = document.createElement('option');
        opt.value = i;
        // Try to find a friendly name from available_screens
        const scr = screens.find(s => s.id === 'pad_' + i);
        opt.textContent = scr ? scr.name : 'Pad ' + (i + 1);
        sel.appendChild(opt);
    }
    sel.value = padState.templatePad;
}

// Load template buttons asynchronously for ghost rendering
async function padLoadTemplateButtons() {
    padState.templateButtons = [];
    if (padState.templatePad < 0) return;
    const page = padState.page;
    const template = padState.templatePad;
    const section = document.getElementById('pad-config-section');
    try {
        const resp = await fetch('/api/pad?page=' + template);
        if (!resp.ok) return;
        const json = await resp.json();
        if (page !== padState.page || template !== padState.templatePad || document.getElementById('pad-config-section') !== section) return;
        padState.templateButtons = (json.buttons && Array.isArray(json.buttons)) ? json.buttons : [];
    } catch (e) {
        // Silently ignore — template just won't show ghosts
    }
}

function padPopulateScreenDropdown() {
    var prefixes = padActionPrefixes('tap').concat(padActionPrefixes('lp'), padLevelActionPrefixes());
    prefixes.push(...padWidgetActionPrefixes());
    actionEditorPopulateScreens(
        prefixes,
        deviceInfoCache ? deviceInfoCache.available_screens : null
    );
    // Populate wake-screen dropdown (keep first "(stay on this screen)" option)
    const wakeSel = document.getElementById('pad-wake-screen');
    if (wakeSel && deviceInfoCache && deviceInfoCache.available_screens) {
        const wakeScreen = wakeSel.value;
        while (wakeSel.options.length > 1) wakeSel.remove(1);
        deviceInfoCache.available_screens.forEach(s => {
            const opt = document.createElement('option');
            opt.value = s.id;
            opt.textContent = s.name;
            wakeSel.appendChild(opt);
        });
        wakeSel.value = wakeScreen;
    }
}

// Cached sound file list (populated at init, used synchronously on dialog open)
// @portal-if HAS_SOUND_PLAYER
var padSoundListCache = [];
let padSoundListLoading = false;

// Fetch sound list from device and update cache
function padFetchSoundList() {
    const section = document.getElementById('pad-config-section');
    return portalFileManagerClient.listAll('sounds', '/sounds')
        .then(function(entries) { return entries.map(function(entry) { return entry.asset_id; }); })
        .then(function(sounds) { padSoundListCache = sounds; })
        .catch(function(error) { showMessage('Could not load sounds: ' + error.message, 'error'); })
        .finally(function() {
            if (document.getElementById('pad-config-section') !== section) return;
            padSoundListLoading = false;
            padPopulateSoundDropdown();
        });
}

// Populate sound file dropdowns in action editors (synchronous, uses cache)
function padPopulateSoundDropdown() {
    var prefixes = padActionPrefixes('tap').concat(padActionPrefixes('lp'), padLevelActionPrefixes());
    prefixes.push(...padWidgetActionPrefixes());
    actionEditorPopulateSounds(prefixes, padSoundListCache);
    prefixes.forEach(function(prefix) {
        var select = document.getElementById(prefix + '-sound-alert-file');
        if (select) select.disabled = padSoundListLoading;
    });
}
// @portal-endif

function padRefreshWidgetEditor() {
    const widget = document.getElementById('pad-edit-widget-type');
    const editor = widget && padWidgetEditor(widget.value);
    if (editor && editor.refresh) editor.refresh();
    padRefreshActionBindingHints();
}

function padContentFitWarning() {
    const warning = document.getElementById('pad-edit-content-fit-warning');
    const layout = document.getElementById('pad-edit-content-layout');
    if (!warning || !layout) return;
    warning.textContent = '';
    const width = Number(deviceInfoCache && deviceInfoCache.display_coord_width);
    const height = Number(deviceInfoCache && deviceInfoCache.display_coord_height);
    if (!width || !height || !layout.value) return;
    const gap = Number(padGetEffectiveDefault('button_spacing_px')) || 0;
    const columns = padComputeAxisTrackSizes(padState.cols, padGetTrackAvailableSize('columns', width),
        gap, padState.columnWidthsPx).sizes;
    const rows = padComputeAxisTrackSizes(padState.rows, padGetTrackAvailableSize('rows', height),
        gap, padState.rowHeightsPx).sizes;
    const value = id => document.getElementById(id).value;
    const padding = Number(value('pad-edit-content-pad')) || 0;
    const border = Number(value('pad-edit-border-width')) || 0;
    const innerWidth = Math.max(0, padTrackSpanSize(columns, padState.editCol,
        Number(value('pad-edit-col-span')) || 1, gap) - 2 * (padding + border));
    const innerHeight = Math.max(0, padTrackSpanSize(rows, padState.editRow,
        Number(value('pad-edit-row-span')) || 1, gap) - 2 * (padding + border));
    const labels = ['top', 'center', 'bottom'].map((slot, index) => {
        if (!value('pad-edit-label-' + slot)) return 0;
        const style = value('pad-edit-label-' + slot + '-style') ||
            padState.buttonDefaults['label_' + slot + '_style'] || '';
        const size = /(?:^|;)\s*font_size\s*:\s*(\d+)/i.exec(style);
        const upscale = /(?:^|;)\s*font_upscale\s*:\s*([\d.]+)/i.exec(style);
        const wrap = /(?:^|;)\s*mode\s*:\s*wrap(?:\s*;|$)/i.test(style);
        return (size ? Number(size[1]) : index === 1 ? 24 : 14) *
            (upscale ? Number(upscale[1]) : 1) * (wrap ? 2 : 1);
    });
    const position = layout.value;
    const type = value('pad-edit-widget-type');
    const widget = !!type;
    const centered = (type === 'rocker' || type === 'numericrocker') &&
        value('pad-edit-rocker-group-layout') !== 'beside';
    const hasIcon = !!padIconEditorReadDraft();
    let groupWidth = innerWidth;
    let groupHeight = innerHeight;
    const size = Number(value('pad-edit-group-width')) || 50;
    if (centered) {
        const horizontal = value(type === 'rocker' ? 'pad-edit-rocker-axis' : 'pad-edit-numericrocker-axis') === 'horizontal';
        const span = horizontal ? innerWidth : innerHeight;
        let lane = Math.max(0, span - 36);
        if (type === 'numericrocker') {
            const small = Number(value('pad-edit-numericrocker-small-step')) > 0;
            const large = Number(value('pad-edit-numericrocker-large-step')) > 0;
            const scale = Math.max(50, Math.min(150, Number(value('pad-edit-numericrocker-zone-scale')) || 100));
            const outerTarget = large ? 12 : 0;
            const innerTarget = small ? 15 : 0;
            let outer = large ? Math.min(span, Math.max(40, Math.floor(span * outerTarget * scale / 10000))) : 0;
            let inner = small ? Math.min(span, Math.max(40, Math.floor(span * innerTarget * scale / 10000))) : 0;
            const minimum = Math.floor(span / 10);
            if (2 * (outer + inner) + minimum > span) {
                const available = Math.max(4, span - minimum);
                const denominator = Math.max(1, 2 * (outerTarget + innerTarget));
                outer = large ? Math.max(1, Math.floor(available * outerTarget / denominator)) : 0;
                inner = small ? Math.max(1, Math.floor(available * innerTarget / denominator)) : 0;
            }
            lane = Math.max(0, span - 2 * (outer + inner));
        }
        const extent = Math.min(lane, span * size / 100);
        if (horizontal) groupWidth = extent;
        else groupHeight = extent;
    } else if (widget && (position === 'left' || position === 'right')) {
        groupWidth = Math.floor(Math.max(0, innerWidth - 4) *
            size / 100);
    } else if (widget && !position.startsWith('overlay-')) {
        groupHeight = Math.floor(Math.max(0, innerHeight - 4) * size / 100);
    }
    const requestedHeight = labels.reduce((sum, height) => sum + height, 0);
    if (labels.some(Boolean) || hasIcon) {
        if (!groupWidth || requestedHeight > groupHeight ||
            (hasIcon && requestedHeight && groupHeight <= requestedHeight + 4 &&
             ['above', 'below'].includes(value('pad-edit-icon-position')))) {
            warning.textContent = 'Content may not fit in this button. Labels or the icon can be clipped; reduce sizes or enlarge the button. Font measurements are approximate.';
        }
    }
}

function padContentLayoutRefresh() {
    const type = document.getElementById('pad-edit-widget-type').value;
    const rocker = type === 'rocker' || type === 'numericrocker';
    const centered = rocker && document.getElementById('pad-edit-rocker-group-layout').value !== 'beside';
    document.getElementById('pad-edit-rocker-group-layout-group').style.display = rocker ? '' : 'none';
    document.getElementById('pad-edit-content-layout-group').style.display = type && !centered ? '' : 'none';
    const overlay = !centered && document.getElementById('pad-edit-content-layout').value.startsWith('overlay-');
    document.getElementById('pad-edit-group-width-group').style.display = type && !overlay ? '' : 'none';
    document.getElementById('pad-edit-overlay-backdrop-group').style.display = type && overlay ? '' : 'none';
    if (typeof padIconEditorRefresh === 'function') padIconEditorRefresh();
    padContentFitWarning();
}

function padWidgetTypeChanged() {
    const wtype = document.getElementById('pad-edit-widget-type').value;
    const editor = padWidgetEditor(wtype);
    padWidgetEditorsRefresh(wtype);
    padFillRefreshVisibility();
    padRefreshWidgetEditor();
    padContentLayoutRefresh();
    padSetImageCapabilityVisibility(deviceInfoCache, !!(editor && editor.replacesContent));
    var confirmGroup = document.getElementById('pad-edit-confirm-group');
    var confirmInput = document.getElementById('pad-edit-confirm');
    if (confirmGroup) confirmGroup.style.display = wtype ? 'none' : '';
    if (wtype && confirmInput) {
        confirmInput.checked = false;
        padConfirmChanged();
    }
    // Refresh icon position visibility (widgets may override layout)
    padIconEditorRefresh();

    const actionPolicy = editor ? editor.actions : { tap: true, longPress: true };
    var navigationGroup = document.getElementById('pad-edit-input-navigation');
    if (navigationGroup) navigationGroup.style.display = editor && editor.supported !== false && editor.inputNavigation ? '' : 'none';
    const labels = actionPolicy.labels ? actionPolicy.labels() : ['Tap action', 'Long-press action'];
    var tapBase = labels[0];
    var lpBase = labels[1];
    ['tap', 'lp'].forEach(function(gesture, index) {
        var heading = document.getElementById('pad-edit-' + gesture + '-heading');
        if (heading) heading.textContent = labels[index] + 's';
    });
    actionEditorListSetLabels(padActionPrefixes('tap'), padDefaultActionLabels(tapBase));
    actionEditorListSetLabels(padActionPrefixes('lp'), padDefaultActionLabels(lpBase));

    var lpActionsContainer = document.getElementById('pad-edit-lp-actions');
    if (lpActionsContainer) lpActionsContainer.style.display = actionPolicy.longPress ? '' : 'none';
    var lpHeading = document.getElementById('pad-edit-lp-heading');
    if (lpHeading) lpHeading.style.display = actionPolicy.longPress ? '' : 'none';
    ['pad-edit-tap-heading', 'pad-edit-tap-actions'].forEach(function(id) {
        var element = document.getElementById(id);
        if (element) element.style.display = actionPolicy.tap ? '' : 'none';
    });

}

async function padLoadPage(page, defaultsReady, selectedLayer, throwOnError = false) {
    const generation = ++padLoadGeneration;
    let actionsReset = false;
    let backgroundsReset = false;
    const section = document.getElementById('pad-config-section');
    const current = () => generation === padLoadGeneration && document.getElementById('pad-config-section') === section;
    if (typeof padWorkspaceReset === 'function') padWorkspaceReset();
    if (typeof padWorkspace !== 'undefined' && padWorkspace) padWorkspace.loading = true;
    padState.page = page;
    padState.loadPending = true;
    padState.loadError = 'Pad ' + (page + 1) + ' has not loaded. Reload it before saving.';
    padState.selectedLayer = selectedLayer === 'overlay' ? 'overlay' : 'main';
    padState.layerSelections = { main: null, overlay: null };
    const screen = (deviceInfoCache.available_screens || []).find(screen => screen.id === 'pad_' + page);
    document.getElementById('pad-name').value = screen ? screen.name.replace(/^Pad \d+: /, '').replace(/^Pad \d+$/, '') : '';
    padState.rawJson = null;
    padState.mainButtons = [];
    padState.overlayButtons = [];
    padState.bindings = [];
    padState.importedIconSources = {};
    padState.importedIconSourceIds = {};
    padState.padActions = [];
    padState.templatePad = -1;
    document.getElementById('pad-button-shadow').value = 'inherit';
    padState.templateButtons = [];
    padPruneDraftIconSources();
    padClearDirty();

    try {
        const [resp] = await Promise.all([
            fetch('/api/pad?page=' + page),
            defaultsReady || (padState.appearanceDefaultsReady ? Promise.resolve() : padLoadButtonDefaultsFromDevice())
        ]);
        if (!current()) return;
        if (resp.status === 404) {
            // No config for this page — show empty grid
            padState.cols = 3;
            padState.rows = 2;
            padTrackLoad({});
            document.getElementById('pad-cols').value = padState.cols;
            document.getElementById('pad-rows').value = padState.rows;
            document.getElementById('pad-name').value = '';
            document.getElementById('pad-wake-screen').value = '';
            padLoadBackgroundImage('');
            padInitBindableColor(document.getElementById('pad-page-bg-color-wrap'));
            padSetBindableColor('pad-edit-page-bg-color', padGetEffectiveDefault('default_pad_bg_color'));
            document.getElementById('pad-page-bg-mode').value = 'inherit';
            padPageBackgroundModeChanged();
            padState.bindings = [];
            padLoadLevelActions([]);
            padState.templatePad = -1;
            padState.templateButtons = [];
            padRenderBindings();
            padPopulateTemplateDropdown(page);
            padCacheColors(page, [], padGetEffectiveDefault('default_pad_bg_color'));
            padRenderGrid();
            padState.loadError = null;
            return;
        }
        if (!resp.ok) throw new Error('HTTP ' + resp.status);

        const json = await resp.json();
        if (!current()) return;
        if (!json || typeof json !== 'object' || Array.isArray(json) ||
            (json.buttons !== undefined && !Array.isArray(json.buttons)) ||
            (json.overlay_buttons !== undefined && !Array.isArray(json.overlay_buttons)))
            throw new Error('Invalid pad document.');
        padCheckImportedKeys(json);
        actionsReset = padResetOlderActions(json);
        padCheckImportedActionFormat(json);
        backgroundsReset = padResetUnsupportedBackgrounds(json);
        padState.rawJson = json;
        const maxCols = (deviceInfoCache && deviceInfoCache.max_grid_cols) || 8;
        const maxRows = (deviceInfoCache && deviceInfoCache.max_grid_rows) || 8;
        padState.cols = Math.min(json.cols || 3, maxCols);
        padState.rows = Math.min(json.rows || 2, maxRows);
        padTrackLoad(json);

        document.getElementById('pad-cols').value = padState.cols;
        document.getElementById('pad-rows').value = padState.rows;
        document.getElementById('pad-name').value = json.name || '';
        document.getElementById('pad-wake-screen').value = json.wake_screen || '';
        padLoadBackgroundImage(json.bg_image_path);
        padInitBindableColor(document.getElementById('pad-page-bg-color-wrap'));
        padSetBindableColor('pad-edit-page-bg-color', json.bg_color || padGetEffectiveDefault('default_pad_bg_color'));
        document.getElementById('pad-page-bg-mode').value = json.bg_color ? 'override' : 'inherit';
        padPageBackgroundModeChanged();
        document.getElementById('pad-button-shadow').value = json.button_shadow || 'inherit';

        // Load pad bindings
        padState.bindings = padBindingsFromJson(json.bindings);
        padRenderBindings();
        padLoadLevelActions(json.pad_actions);

        // Load template pad setting
        padState.templatePad = (json.template_pad !== undefined && json.template_pad !== null) ? json.template_pad : -1;
        padPopulateTemplateDropdown(page);
        await padLoadTemplateButtons();
        if (!current()) return;

        // Index buttons by "col,row" for easy lookup
        padState.mainButtons = [];
        padState.overlayButtons = [];
        if (json.buttons && Array.isArray(json.buttons)) {
            json.buttons.forEach(b => {
                padState.mainButtons.push(Object.assign({}, b));
            });
        }
        if (json.overlay_buttons !== undefined && !Array.isArray(json.overlay_buttons))
            throw new Error('Invalid overlay_buttons collection');
        padState.overlayButtons = (json.overlay_buttons || []).map(b => Object.assign({}, b));

        // Cache colors for cross-pad swatches
        padCacheColors(page, padState.mainButtons.concat(padState.overlayButtons),
                   padColorToHex(json.bg_color || padGetEffectiveDefault('default_pad_bg_color'), padGetEffectiveDefault('default_pad_bg_color')));
        padRenderGrid();
        padState.loadError = null;
        if (actionsReset || backgroundsReset) showMessage([
            actionsReset && PAD_ACTION_RESET_WARNING, backgroundsReset && PAD_BACKGROUND_RESET_WARNING,
        ].filter(Boolean).join(' '), 'info');
    } catch (err) {
        if (!current()) return;
        console.error('padLoadPage error:', err);
        padState.loadError = 'Pad ' + (page + 1) + ' could not be loaded: ' + err.message + '. Reload it before saving.';
        if (throwOnError) throw err;
        showMessage(padState.loadError, 'error');
        padRenderGrid();
    } finally {
        // Loading action lists, bindings, and template buttons can update
        // controls after the initial reset. A settled page is the clean
        // baseline, except when unsupported values were removed from the draft.
        if (current()) {
            padState.loadPending = false;
            if (typeof padWorkspace !== 'undefined' && padWorkspace) padWorkspace.loading = false;
            if ((actionsReset || backgroundsReset) && !padState.loadError) padMarkDirty();
            else padClearDirty();
        }
    }
}

function padCloneJson(value) {
    return JSON.parse(JSON.stringify(value));
}

function padBuildSaveContext() {
    const tracks = padTrackValidate(true);
    if (!tracks.valid) {
        const axis = tracks.rows.status !== 'valid' ? 'rows' : 'columns';
        const field = padTrackField(axis);
        const section = document.getElementById('pad-custom-track-sizes-section');
        if (section) section.open = true;
        padState.trackValidationError = true;
        throw Object.assign(new Error(tracks[axis].message), {
            trackFieldId: field && field.id,
            trackAxis: axis,
        });
    }
    padState.rowHeightsPx = tracks.rows.sizes;
    padState.columnWidthsPx = tracks.columns.sizes;
    if (typeof padWorkspaceValidate === 'function') padWorkspaceValidate();
    const snapshot = {
        page: padState.page,
        cols: padState.cols,
        rows: padState.rows,
        rawJson: padCloneJson(padState.rawJson || {}),
        mainButtons: padCloneJson(padState.mainButtons || []),
        overlayButtons: padCloneJson(padState.overlayButtons || []),
        bindings: padCloneJson(padState.bindings || []),
    };

    // Merge-on-save: start with rawJson as base, overlay our changes
    const payload = snapshot.rawJson;
    payload.layout = payload.layout || 'grid';
    payload.cols = snapshot.cols;
    payload.rows = snapshot.rows;
    if (tracks.columns.sizes.some(size => size > 0)) payload.column_widths_px = tracks.columns.sizes;
    else delete payload.column_widths_px;
    if (tracks.rows.sizes.some(size => size > 0)) payload.row_heights_px = tracks.rows.sizes;
    else delete payload.row_heights_px;
    const padName = document.getElementById('pad-name').value.trim();
    if (padName) payload.name = padName;
    else delete payload.name;
    const wakeScreen = document.getElementById('pad-wake-screen').value;
    if (wakeScreen) payload.wake_screen = wakeScreen;
    else delete payload.wake_screen;
    const padShadow = document.getElementById('pad-button-shadow').value;
    if (padShadow !== 'inherit') payload.button_shadow = padShadow;
    else delete payload.button_shadow;
    const pageBgC = padGetBindableColor('pad-edit-page-bg-color');
    const pageBgMode = document.getElementById('pad-page-bg-mode').value;
    if (pageBgMode === 'override' && pageBgC) {
        payload.bg_color = pageBgC.startsWith('#') ? pageBgC.slice(1) : pageBgC;
    } else {
        delete payload.bg_color;
    }
    delete payload.bg_color_default;
    if (padState.backgroundImagePath) payload.bg_image_path = padState.backgroundImagePath;
    else delete payload.bg_image_path;

    // Strip legacy pad-level button_defaults (now device-level)
    delete payload.button_defaults;

    // Pad bindings → dict (skip entries with invalid names)
    if (snapshot.bindings.length > 0) {
        var badNames = snapshot.bindings.filter(function(b) { return b.name && !padIsValidBindingName(b.name); });
        if (badNames.length > 0) {
            const fieldIds = snapshot.bindings.map((binding, index) => binding.name && !padIsValidBindingName(binding.name) ? 'pad-binding-name-' + index : null).filter(Boolean);
            throw Object.assign(new Error('Invalid binding name(s): ' + badNames.map(function(b) { return '"' + b.name + '"'; }).join(', ') + '\nNames must start with a letter and contain only letters, digits, or underscores.'), { fieldIds });
        }
        var bd = padBindingsToDict(snapshot.bindings);
        if (bd) payload.bindings = bd;
        else delete payload.bindings;
    } else {
        delete payload.bindings;
    }

    var padActions = padCloneJson(padBuildLevelActions());
    if (payload.action_format_version === undefined) payload.action_format_version = PAD_ACTION_FORMAT_VERSION;
    if (padActions.length > 0) payload.pad_actions = padActions;
    else delete payload.pad_actions;

    // Validate pad-level binding values before save
    if (typeof bindingValidatePadBindings === 'function') {
        var bvPad = bindingValidatePadBindings();
        if (!bvPad.valid) {
            throw new Error(bvPad.count + ' pad binding error' + (bvPad.count > 1 ? 's' : '') + ' — check highlighted fields');
        }
    }

    // Validate pad and button defaults binding fields
    if (typeof bindingValidateDefaults === 'function') {
        var bvDef = bindingValidateDefaults();
        if (!bvDef.valid) {
            throw new Error(bvDef.count + ' pad and button defaults error' + (bvDef.count > 1 ? 's' : '') + ' — check highlighted fields');
        }
    }

    // Template pad
    var tpl = parseInt(document.getElementById('pad-template-pad').value);
    if (tpl >= 0) {
        payload.template_pad = tpl;
    } else {
        delete payload.template_pad;
    }

    payload.buttons = snapshot.mainButtons;
    if (snapshot.overlayButtons.length) payload.overlay_buttons = snapshot.overlayButtons;
    else delete payload.overlay_buttons;

    // Convert color ints to hex strings for JSON
    payload.buttons.forEach(b => padColorsToHex(b));
    if (payload.overlay_buttons) payload.overlay_buttons.forEach(b => padColorsToHex(b));

    // On boards with DISPLAY_BLANK_ON_SAVE, heavy PSRAM I/O during icon
    // upload causes DMA bus contention → cyan flashes on MIPI-DSI panels.
    // Blank the backlight for the entire save sequence and restore after.
    return {
        page: snapshot.page,
        iconSources: {
            byCatalogId: typeof padDraftIconSources === 'undefined' ? {} :
                Object.fromEntries(Array.from(padDraftIconSources, ([id, record]) => [id, padCloneJson(record)])),
            bySourceId: padCloneJson(padState.importedIconSources || {}),
            byDraftId: padCloneJson(padState.draftIconSources || {}),
            sourceIdMap: padCloneJson(padState.importedIconSourceIds || {}),
        },
        templatePage: padState.templatePad,
        templateButtons: padCloneJson(padState.templateButtons || []),
        iconLayout: padCaptureIconLayout(),
        name: padName,
        body: JSON.stringify(payload),
        blankOnSave: Boolean(deviceInfoCache && deviceInfoCache.display_blank_on_save),
    };
}

function padPageBackgroundModeChanged() {
    const mode = document.getElementById('pad-page-bg-mode');
    const input = document.getElementById('pad-edit-page-bg-color');
    if (!mode || !input) return;
    const inherits = mode.value === 'inherit';
    input.readOnly = inherits;
    input.parentElement.style.opacity = inherits ? '0.65' : '';
    if (inherits) {
        padSetBindableColor('pad-edit-page-bg-color', padGetEffectiveDefault('default_pad_bg_color'));
    }
}

async function padSetSaveBrightness(brightness) {
    const response = await fetch('/api/component/display/brightness', {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ brightness: brightness }),
    });
    if (!response.ok) throw new Error('Failed to set display brightness: HTTP ' + response.status);
}

let padPersistenceQueue = Promise.resolve();

function padQueuePersistenceOperation(operation) {
    const save = padPersistenceQueue.then(operation);
    // Keep the queue usable after a failed save while preserving that failure
    // for the caller that initiated it.
    padPersistenceQueue = save.catch(() => {});
    return save;
}

function padQueuePersistence(context) {
    return padQueuePersistenceOperation(async () => padPersistPage(await padPreparePageSave(context)));
}

function padQueuePreparedPersistence(prepared) {
    return padQueuePersistenceOperation(() => padPersistPage(prepared));
}

async function padPersistPage(context) {
    let savedBrightness = 0;
    let brightnessBlanked = false;

    try {
        await padUploadIconSources(context);
        const body = JSON.stringify(context.payload);
        if (new TextEncoder().encode(body).length > 48 * 1024)
            throw new Error('Pad config exceeds the 48 KiB save limit.');

        if (context.blankOnSave) {
            const cfgResp = await fetch('/api/config');
            if (!cfgResp.ok) throw new Error('Failed to read display brightness: HTTP ' + cfgResp.status);
            const cfg = await cfgResp.json();
            savedBrightness = cfg.current_backlight_brightness ?? cfg.backlight_brightness ?? 80;
            await padSetSaveBrightness(0);
            brightnessBlanked = true;
        }

        await padInstallPreparedIcons(context);

        if (context.operation) context.operation.stage('Saving configuration');
        const resp = await fetch('/api/pad?page=' + context.page, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body,
        });
        if (!resp.ok) {
            const err = await resp.json().catch(() => ({}));
            throw new Error(err.message || err.error || 'HTTP ' + resp.status);
        }

        if (context.saveState) context.saveState.committed = true;
        if (context.operation) context.operation.stage('Finishing save');

        if (context.blankOnSave) {
            // Wait for LVGL to rebuild tiles and render into the framebuffer
            await new Promise(r => setTimeout(r, 500));
        }
        return context;
    } finally {
        if (brightnessBlanked) {
            await padSetSaveBrightness(savedBrightness);
        }
    }
}

async function padSavePage(options) {
    const bulk = Boolean(options && options.bulk);
    const operation = options && options.operation;
    const saveState = { committed: false };
    try {
        const section = document.getElementById('pad-config-section');
        let context;
        try {
            if (!bulk && padState.loadError) throw new Error(padState.loadError);
            if (!bulk && !padState.appearanceDefaultsReady) throw new Error('Reload pad and button defaults before saving.');
            context = padBuildSaveContext();
        } catch (error) {
            if (bulk) throw error;
            padDialogShowValidationError(error);
            if (error.trackFieldId) {
                const field = document.getElementById(error.trackFieldId);
                if (field) {
                    padTrackSetError(error.trackAxis, error.message);
                    field.focus();
                }
            }
            return null;
        }
        const workspace = typeof padWorkspace !== 'undefined' ? padWorkspace : null;
        const revision = workspace ? workspace.revision : 0;
        const selectedLayer = padState.selectedLayer;
        context.operation = operation;
        context.saveState = saveState;
        if (operation) operation.stage('Waiting to save');
        const persisted = await padQueuePersistence(context);
        saveState.committed = true;
        if (persisted && persisted.iconSources && (bulk || padState.page === context.page))
            padState.importedIconSourceIds = padCloneJson(persisted.iconSources.sourceIdMap || {});

        if (!bulk && (document.getElementById('pad-config-section') !== section || padState.page !== context.page ||
            (workspace && (workspace !== padWorkspace || workspace.revision !== revision)))) return context;

        padClearDirty();
        if (typeof padWorkspaceRefresh === 'function') padWorkspaceRefresh();

        if (!bulk) {
            if (operation) operation.stage('Refreshing editor');
            // Refresh deviceInfoCache so target screen dropdowns pick up new pad names.
            await getDeviceInfo(true);
            if (document.getElementById('pad-config-section') !== section || padState.page !== context.page ||
                (workspace && workspace.revision !== revision)) return context;
            const selected = workspace && workspace.selected
                ? [padState.selectedLayer, padState.editCol, padState.editRow, workspace.scope, workspace.tab]
                : null;
            const body = selected ? workspace.root.querySelector('.pad-edit-body') : null;
            const scroll = body ? body.scrollTop : 0;
            const groups = body ? Array.from(body.querySelectorAll('details'), group => group.open) : [];
            // Reload to get canonical version from device.
            await padLoadPage(context.page, undefined, selectedLayer, Boolean(operation));
            if (selected && workspace === padWorkspace && padState.page === context.page) {
                padState.selectedLayer = selected[0];
                if (typeof padWorkspaceRenderLayer === 'function') padWorkspaceRenderLayer();
                padDialogOpen(selected[1], selected[2]);
                padWorkspaceSetScope(selected[3]);
                padWorkspace.tab = selected[4];
                padWorkspaceRenderTabs();
                body.querySelectorAll('details').forEach((group, index) => { group.open = groups[index]; });
                body.scrollTop = scroll;
            }
        }
        showMessage('Pad ' + (context.page + 1) + ' saved', 'success');
        return context;
    } catch (err) {
        console.error('padSavePage error:', err);
        if (bulk) throw err;
        if (operation) throw new Error((saveState.committed ? 'Pad saved, but finishing the save failed: ' :
            'Save could not be confirmed. Some changes may have reached the device. ') + err.message);
        showMessage('Save failed: ' + err.message, 'error');
        return null;
    }
}

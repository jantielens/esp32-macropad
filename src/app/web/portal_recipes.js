// portal_recipes.js - Recipe catalog loading and provisioning.
// Recipes are browser-supplied declarative pad layouts. The device remains
// the authority for component and pad validation when each change is saved.

const RECIPE_CATALOG_SCHEMA = 1;
const RECIPE_CATALOG_MAX_BYTES = 64 * 1024;

let recipeState = {
    catalog: null,
    selected: null,
    pad: null,
    placement: null,
    buttonSizes: null,
    installedPadPage: null,
    installing: false,
    padLoadId: 0,
    emptyPlacement: null,
    resizeSuggestion: null,
    installationComplete: false,
};

const RECIPE_SHAPES = {
    square: 1,
    wide: 1.75,
    tall: 1 / 1.75,
    very_wide: 3,
    very_tall: 1 / 3,
};

const RECIPE_SIZE_MIN_SPANS = { S: 1, M: 2, L: 3 };

function recipeError(message) { throw new Error(message); }

function recipeIsObject(value) {
    return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function recipeBounds(buttons) {
    let cols = 0;
    let rows = 0;
    buttons.forEach(function (button) {
        cols = Math.max(cols, button.col_offset + (button.col_span || 1));
        rows = Math.max(rows, button.row_offset + (button.row_span || 1));
    });
    return { cols: cols, rows: rows };
}

function recipeIsFlowLayout(layout) {
    return layout.flow !== undefined;
}

function recipeIsFull(recipe) {
    return recipe.mode === 'full';
}

function recipeValidateFullPads(recipe, limits, maxButtons) {
    const ids = new Set();
    if (!Array.isArray(recipe.pads) || !recipe.pads.length) recipeError('Full recipes need a non-empty pads array.');
    recipe.pads.forEach(function (entry) {
        if (!recipeIsObject(entry) || !/^[a-z][a-z0-9_]*$/.test(entry.id || '') || ids.has(entry.id)) {
            recipeError('Full recipe pads need unique lowercase IDs using letters, digits, or underscores.');
        }
        ids.add(entry.id);
        const pad = entry.config;
        if (!recipeIsObject(pad) || pad.layout !== 'grid' ||
            !Number.isInteger(pad.cols) || pad.cols < 1 || pad.cols > limits.cols ||
            !Number.isInteger(pad.rows) || pad.rows < 1 || pad.rows > limits.rows ||
            !Array.isArray(pad.buttons) ||
            (pad.overlay_buttons !== undefined && !Array.isArray(pad.overlay_buttons))) {
            recipeError('Full recipe pad "' + entry.id + '" needs a supported fixed grid and button arrays.');
        }
        if (pad.buttons.length + (pad.overlay_buttons || []).length > maxButtons) {
            recipeError('Pad "' + entry.id + '" exceeds the combined Main and Overlay button limit of ' + maxButtons + '.');
        }
        for (const layer of [pad.buttons, pad.overlay_buttons || []]) {
            const occupied = new Set();
            for (const button of layer) {
                if (!recipeIsObject(button)) recipeError('Full recipe buttons must be objects.');
                const colSpan = button.col_span === undefined ? 1 : button.col_span;
                const rowSpan = button.row_span === undefined ? 1 : button.row_span;
                if (!Number.isInteger(button.col) || !Number.isInteger(button.row) ||
                    !Number.isInteger(colSpan) || colSpan < 1 || !Number.isInteger(rowSpan) || rowSpan < 1 ||
                    !recipeRectangleFits(pad, occupied, button.col, button.row, colSpan, rowSpan)) {
                    recipeError('Pad "' + entry.id + '" has overlapping or out-of-grid buttons within a layer.');
                }
                recipeMarkRectangle(occupied, Object.assign({}, button, { col_span: colSpan, row_span: rowSpan }));
            }
        }
    });
}

function recipeValidateCatalog(catalog) {
    if (!recipeIsObject(catalog) || catalog.schema !== RECIPE_CATALOG_SCHEMA ||
        typeof catalog.catalog_version !== 'string' || !Array.isArray(catalog.recipes)) {
        recipeError('Catalog must contain schema, catalog_version, and recipes.');
    }
    const seen = new Set();
    catalog.recipes.forEach(function (recipe) {
        if (!recipeIsObject(recipe) || !/^[a-z0-9][a-z0-9-]*$/.test(recipe.id || '') ||
            typeof recipe.name !== 'string' || !recipe.name ||
            typeof recipe.description !== 'string' || !recipe.description) {
            recipeError('Every recipe needs id, name, and description.');
        }
        if (recipe.mode !== undefined && !['partial', 'full'].includes(recipe.mode)) {
            recipeError('Recipe mode must be partial or full.');
        }
        if (recipeIsFull(recipe)) {
            if (recipe.layout !== undefined) recipeError('Full recipes use pads, not layout.buttons.');
            recipeValidateFullPads(recipe, { cols: 10, rows: 10 }, 64);
        } else if (recipe.pads !== undefined || !recipeIsObject(recipe.layout) ||
            !Array.isArray(recipe.layout.buttons) || !recipe.layout.buttons.length) {
            recipeError('Partial recipes need layout.buttons, not pads.');
        }
        if (seen.has(recipe.id)) recipeError('Recipe ids must be unique.');
        seen.add(recipe.id);
        if (recipe.device_classes !== undefined &&
            (!Array.isArray(recipe.device_classes) || !recipe.device_classes.length ||
                recipe.device_classes.some(function (slug) { return typeof slug !== 'string' || !/^[A-Za-z0-9][A-Za-z0-9_-]*$/.test(slug); }))) {
            recipeError('Recipe device_classes must be a non-empty array of device-class slugs.');
        }
        if (recipe.requires !== undefined &&
            (!Array.isArray(recipe.requires) || recipe.requires.some(function (item) { return !['display', 'mqtt', 'audio', 'alarm', 'sound_player', 'ttf_fonts'].includes(item); }))) {
            recipeError('Recipe requirements must be display, mqtt, audio, alarm, sound_player, or ttf_fonts.');
        }
        if (recipe.fonts !== undefined) {
            if (!Array.isArray(recipe.fonts)) recipeError('Recipe fonts must be an array.');
            const names = new Set();
            recipe.fonts.forEach(function (font) {
                if (!recipeIsObject(font) || typeof font.name !== 'string' || !/^[a-z0-9_-]{1,31}$/.test(font.name) ||
                    typeof font.url !== 'string') recipeError('Recipe fonts need a valid name and HTTPS URL.');
                let url;
                try { url = new URL(font.url); } catch (_) { recipeError('Recipe fonts need a valid HTTPS URL.'); }
                if (url.protocol !== 'https:' || url.username || url.password) recipeError('Recipe fonts need a valid HTTPS URL.');
                if (names.has(font.name)) recipeError('Recipe font names must be unique.');
                names.add(font.name);
            });
        }
        if (recipe.confirmation !== undefined && (typeof recipe.confirmation !== 'string' || !recipe.confirmation.trim())) {
            recipeError('Recipe confirmation must be non-empty text.');
        }
        if (recipe.post_install !== undefined) {
            const followup = recipe.post_install;
            if (!recipeIsObject(followup) || typeof followup.message !== 'string' || !followup.message.trim() ||
                (followup.links !== undefined && (!Array.isArray(followup.links) || followup.links.some(function (link) {
                    return !recipeIsObject(link) || typeof link.label !== 'string' || !link.label.trim() ||
                        !/^[a-z0-9][a-z0-9_-]*$/.test(link.fragment || '');
                })))) {
                recipeError('Recipe post_install needs a message and optional labeled fragment links.');
            }
        }
        if (recipe.parameters !== undefined && !Array.isArray(recipe.parameters)) {
            recipeError('Recipe parameters must be an array.');
        }
        const parameterIds = new Set();
        (recipe.parameters || []).forEach(function (parameter) {
            if (!recipeIsObject(parameter) || !/^[a-z][a-z0-9_]*$/.test(parameter.id || '') ||
                typeof parameter.label !== 'string' || !parameter.label ||
                !['string', 'number'].includes(parameter.type) ||
                parameter.default === undefined || parameterIds.has(parameter.id) || parameter.id === 'target_pad' ||
                (recipeIsFull(recipe) && parameter.id.startsWith('pad_')) ||
                (parameter.description !== undefined &&
                    (typeof parameter.description !== 'string' || !parameter.description))) {
                recipeError('Each parameter needs a unique id, label, type, and default; target_pad and full-recipe pad_* IDs are reserved.');
            }
            parameterIds.add(parameter.id);
        });
        if (!recipeIsFull(recipe) && recipeIsFlowLayout(recipe.layout)) {
            if (!['row', 'column'].includes(recipe.layout.flow)) {
                recipeError('Recipe flow must be row or column.');
            }
            recipe.layout.buttons.forEach(function (button) {
                if (!recipeIsObject(button) || !Object.prototype.hasOwnProperty.call(RECIPE_SHAPES, button.shape) ||
                    !Object.prototype.hasOwnProperty.call(RECIPE_SIZE_MIN_SPANS, button.size) ||
                    button.col_offset !== undefined || button.row_offset !== undefined ||
                    button.col_span !== undefined || button.row_span !== undefined) {
                    recipeError('Flow recipe buttons need size and shape, without fixed positions or spans.');
                }
            });
        } else if (!recipeIsFull(recipe)) {
            const cells = new Set();
            recipe.layout.buttons.forEach(function (button) {
                if (!recipeIsObject(button) || !Number.isInteger(button.col_offset) ||
                    !Number.isInteger(button.row_offset) || button.col_offset < 0 || button.row_offset < 0) {
                    recipeError('Recipe buttons need non-negative col_offset and row_offset.');
                }
                const colSpan = button.col_span || 1;
                const rowSpan = button.row_span || 1;
                if (!Number.isInteger(colSpan) || !Number.isInteger(rowSpan) || colSpan < 1 || rowSpan < 1) {
                    recipeError('Recipe button spans must be positive whole numbers.');
                }
                for (let row = button.row_offset; row < button.row_offset + rowSpan; row++) {
                    for (let col = button.col_offset; col < button.col_offset + colSpan; col++) {
                        const key = col + ',' + row;
                        if (cells.has(key)) recipeError('Recipe buttons must not overlap.');
                        cells.add(key);
                    }
                }
            });
            const bounds = recipeBounds(recipe.layout.buttons);
            if (bounds.cols > 10 || bounds.rows > 10) recipeError('Recipe layout must fit within a 10x10 pad.');
        }
        if (recipe.provision !== undefined) {
            if (!recipeIsObject(recipe.provision) ||
                (recipe.provision.pad !== undefined && !recipeIsObject(recipe.provision.pad)) ||
                (recipe.provision.components !== undefined && !recipeIsObject(recipe.provision.components))) {
                recipeError('Recipe provision must contain pad and components objects.');
            }
            if (recipe.provision.pad !== undefined) {
                if (recipeIsFull(recipe)) recipeError('Full recipes put pad settings in pads[].config, not provision.pad.');
                const padProvision = recipe.provision.pad;
                if (Object.keys(padProvision).some(function (key) { return key !== 'bindings'; }) ||
                    (padProvision.bindings !== undefined && !recipeIsObject(padProvision.bindings))) {
                    recipeError('Recipe pad provision supports only named bindings.');
                }
                if (padProvision.bindings !== undefined) {
                    Object.keys(padProvision.bindings).forEach(function (name) {
                        if (!/^[a-z][a-z0-9_]*$/.test(name) || typeof padProvision.bindings[name] !== 'string') {
                            recipeError('Recipe bindings need valid names and string values.');
                        }
                    });
                }
            }
        }
        if (recipe.components !== undefined && !recipeIsObject(recipe.components)) {
            recipeError('Recipe components must be an object.');
        }
        if (recipe.provision !== undefined && recipe.components !== undefined) {
            recipeError('Use provision.components instead of components.');
        }
    });
    return catalog;
}

function recipeLoadCatalogJson(text) {
    if (typeof text !== 'string' || new Blob([text]).size > RECIPE_CATALOG_MAX_BYTES) {
        recipeError('Catalog exceeds the 64 KiB limit.');
    }
    let catalog;
    try { catalog = JSON.parse(text); } catch (error) { recipeError('Catalog is not valid JSON.'); }
    return recipeValidateCatalog(catalog);
}

async function recipeLoadDeviceCatalog() {
    const response = await fetch('/api/recipes/catalog');
    if (!response.ok) throw new Error('Failed to load recipe catalog: HTTP ' + response.status);
    recipeState.catalog = recipeLoadCatalogJson(await response.text());
    return recipeState.catalog;
}

function recipeSupports(recipe) {
    return recipeMissingRequirements(recipe).length === 0;
}

function recipeMissingRequirements(recipe) {
    const info = deviceInfoCache || {};
    const requirements = new Set(recipe.requires || []);
    if (recipe.fonts && recipe.fonts.length) requirements.add('ttf_fonts');
    const missing = Array.from(requirements).filter(function (requirement) {
        return requirement !== 'display' && info['has_' + requirement] !== true;
    });
    if (recipe.device_classes && !recipe.device_classes.includes(info.device_class_slug)) {
        missing.push('device class ' + recipe.device_classes.join(' or '));
    }
    return missing;
}

function recipeImpactSummary(recipe) {
    const full = recipeIsFull(recipe);
    const buttonCount = full ? recipe.pads.reduce(function (total, entry) {
        return total + entry.config.buttons.length + (entry.config.overlay_buttons || []).length;
    }, 0) : recipe.layout.buttons.length;
    const parts = [full ? 'Replaces ' + recipe.pads.length + ' complete pad' + (recipe.pads.length === 1 ? '' : 's') :
        'Adds ' + buttonCount + ' button' + (buttonCount === 1 ? '' : 's')];
    if (full) {
        parts.push(buttonCount + ' buttons across Main and Overlay');
    } else if (recipeIsFlowLayout(recipe.layout)) {
        parts.push('adaptive ' + recipe.layout.flow + ' layout');
    } else {
        const bounds = recipeBounds(recipe.layout.buttons);
        parts.push('needs a ' + bounds.cols + 'x' + bounds.rows + ' free area');
    }
    const provision = recipeProvision(recipe);
    const bindingCount = Object.keys((provision.pad && provision.pad.bindings) || {}).length;
    const componentCount = Object.keys(provision.components || {}).length;
    const fontCount = (recipe.fonts || []).length;
    if (fontCount) parts.push('installs ' + fontCount + ' font' + (fontCount === 1 ? '' : 's'));
    if (bindingCount) parts.push('adds ' + bindingCount + ' named binding' + (bindingCount === 1 ? '' : 's'));
    if (componentCount) parts.push('configures ' + componentCount + ' component' + (componentCount === 1 ? '' : 's'));
    return parts.join(' | ');
}

function recipeRenderCatalog() {
    const source = document.getElementById('recipes-source');
    const list = document.getElementById('recipes-list');
    const empty = document.getElementById('recipes-empty');
    if (!source || !list || !empty) return;
    const catalog = recipeState.catalog || {
        schema: RECIPE_CATALOG_SCHEMA, catalog_version: 'device', recipes: [],
    };
    if (recipeState.selected) {
        recipeState.selected = catalog.recipes.find(function (recipe) {
            return recipe.id === recipeState.selected.id;
        }) || null;
    }
    source.textContent = 'Device catalog | Version ' + catalog.catalog_version;
    list.innerHTML = '';
    empty.hidden = catalog.recipes.length !== 0;
    catalog.recipes.forEach(function (recipe) {
        const button = document.createElement('button');
        button.type = 'button';
        button.className = 'recipes-list-item';
        button.disabled = !recipeSupports(recipe);
        const selected = recipeState.selected && recipeState.selected.id === recipe.id;
        button.classList.toggle('selected', selected);
        button.setAttribute('aria-pressed', selected ? 'true' : 'false');
        const title = document.createElement('strong');
        title.textContent = recipe.name;
        const description = document.createElement('span');
        const missing = recipeMissingRequirements(recipe);
        description.textContent = missing.length
            ? 'Requires ' + missing.join(' and ') + '.' : recipe.description;
        button.append(title, description);
        button.addEventListener('click', function () { recipeSelect(recipe); });
        list.appendChild(button);
    });
}

function recipeSelect(recipe) {
    if (recipeState.installing) return;
    recipeState.selected = recipe;
    recipeState.pad = null;
    recipeState.placement = null;
    recipeState.installedPadPage = null;
    recipeState.installationComplete = false;
    ++recipeState.padLoadId;
    document.getElementById('recipe-progress').hidden = true;
    document.getElementById('recipe-post-install-actions').hidden = true;
    document.getElementById('recipe-installed-pad-group').hidden = true;
    recipeRenderCatalog();
    document.getElementById('recipe-detail').hidden = false;
    document.getElementById('recipe-detail-name').textContent = recipe.name;
    document.getElementById('recipe-detail-description').textContent = recipe.description;
    document.getElementById('recipe-impact-summary').textContent = recipeImpactSummary(recipe);
    const parameters = document.getElementById('recipe-parameters');
    parameters.innerHTML = '';
    (recipe.parameters || []).forEach(function (parameter) {
        const group = document.createElement('div');
        group.className = 'form-group mb-3';
        const label = document.createElement('label');
        label.htmlFor = 'recipe-parameter-' + parameter.id;
        label.textContent = parameter.label;
        const input = document.createElement('input');
        input.id = label.htmlFor;
        input.className = 'form-control';
        input.type = parameter.type === 'number' ? 'number' : 'text';
        input.value = String(parameter.default);
        group.append(label, input);
        if (parameter.description) {
            const description = document.createElement('div');
            description.className = 'form-text';
            description.textContent = parameter.description;
            group.appendChild(description);
        }
        parameters.appendChild(group);
    });
    const full = recipeIsFull(recipe);
    document.getElementById('recipe-partial-controls').hidden = full;
    document.getElementById('recipe-full-controls').hidden = !full;
    if (full) recipeRenderFullDestinations(recipe);
    else recipePopulatePads();
}

function recipePadOptions(select) {
    select.innerHTML = '';
    const maxPads = (deviceInfoCache && deviceInfoCache.max_pads) || 8;
    const screens = (deviceInfoCache && deviceInfoCache.available_screens) || [];
    for (let index = 0; index < maxPads; index++) {
        const option = document.createElement('option');
        option.value = String(index);
        const label = 'Pad ' + (index + 1);
        const screen = screens.find(function (entry) { return entry.id === 'pad_' + index; });
        const name = screen && typeof screen.name === 'string' ? screen.name.trim() : '';
        option.textContent = name && name !== label ? label + ': ' + name : label;
        select.appendChild(option);
    }
}

function recipePopulatePads() {
    const select = document.getElementById('recipe-pad-select');
    if (!select) return;
    recipePadOptions(select);
    select.onchange = recipeLoadPad;
    recipeLoadPad();
}

function recipeRenderFullDestinations(recipe) {
    const container = document.getElementById('recipe-full-destinations');
    container.innerHTML = '';
    recipe.pads.forEach(function (entry, index) {
        const group = document.createElement('div');
        group.className = 'form-group mb-3';
        const label = document.createElement('label');
        label.htmlFor = 'recipe-destination-' + entry.id;
        label.textContent = (entry.config.name || entry.id) + ' (' + entry.config.cols + ' x ' + entry.config.rows + ')';
        const select = document.createElement('select');
        select.id = label.htmlFor;
        select.className = 'form-select';
        const prompt = document.createElement('option');
        prompt.value = '';
        prompt.textContent = 'Choose destination pad';
        recipePadOptions(select);
        select.prepend(prompt);
        select.value = index < ((deviceInfoCache && deviceInfoCache.max_pads) || 8) ? String(index) : '';
        select.onchange = function () {
            recipeState.installationComplete = false;
            document.getElementById('recipe-post-install-actions').hidden = true;
        };
        group.append(label, select);
        container.appendChild(group);
    });
    document.getElementById('recipe-install-btn').disabled = false;
}

async function recipeLoadPad() {
    const select = document.getElementById('recipe-pad-select');
    if (!select || !recipeState.selected) return;
    const loadId = ++recipeState.padLoadId;
    const selectedRecipe = recipeState.selected;
    recipeState.installedPadPage = null;
    recipeState.installationComplete = false;
    document.getElementById('recipe-post-install-actions').hidden = true;
    document.getElementById('recipe-followup').hidden = true;
    document.getElementById('recipe-install-btn').disabled = true;
    document.getElementById('recipe-recovery-actions').hidden = true;
    document.getElementById('recipe-placement-grid').innerHTML = '';
    recipeState.pad = null;
    recipeState.placement = null;
    const page = Number(select.value);
    const isFlow = recipeIsFlowLayout(selectedRecipe.layout);
    const bounds = isFlow ? null : recipeBounds(selectedRecipe.layout.buttons);
    const status = document.getElementById('recipe-placement-status');
    try {
        const response = await fetch('/api/pad?page=' + page);
        let pad;
        if (response.status === 404) {
            if (isFlow) throw new Error('Create this pad and choose its grid dimensions before installing an adaptive recipe.');
            pad = { layout: 'grid', cols: bounds.cols, rows: bounds.rows, buttons: [], page: page };
        } else if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        } else {
            pad = await response.json();
            pad.page = page;
        }
        const buttonSizes = await padGetButtonSizes(pad.cols, pad.rows);
        if (pad.layout && pad.layout !== 'grid') throw new Error('This pad does not use a grid layout.');
        const emptyPad = Object.assign({}, pad, { buttons: [] });
        const emptyPlacement = recipeFindPlacement(selectedRecipe.layout, emptyPad, buttonSizes);
        const resizeSuggestion = emptyPlacement ? null : await recipeFindMinimumResize(selectedRecipe.layout, pad);
        if (loadId !== recipeState.padLoadId || selectedRecipe !== recipeState.selected || document.getElementById('recipe-pad-select') !== select) return;
        Object.assign(recipeState, { pad: pad, buttonSizes: buttonSizes, emptyPlacement: emptyPlacement, resizeSuggestion: resizeSuggestion });
        if (!isFlow && (pad.cols < bounds.cols || pad.rows < bounds.rows)) {
            status.textContent = 'This recipe needs a ' + bounds.cols + 'x' + bounds.rows + ' footprint.';
        } else {
            status.textContent = 'Select a free position for the recipe.';
        }
        recipeRenderPlacement();
    } catch (error) {
        if (loadId !== recipeState.padLoadId || selectedRecipe !== recipeState.selected) return;
        recipeState.pad = null;
        status.textContent = 'Unable to load pad: ' + error.message;
        document.getElementById('recipe-placement-grid').innerHTML = '';
    }
}

function recipeRenderRecoveryActions(validCount) {
    const actions = document.getElementById('recipe-recovery-actions');
    const resize = document.getElementById('recipe-resize-grid-btn');
    const clear = document.getElementById('recipe-clear-buttons-btn');
    if (!actions || !resize || !clear) return;
    actions.hidden = true;
    resize.hidden = true;
    clear.hidden = true;
    if (validCount !== 0) return;
    if (recipeState.resizeSuggestion) {
        const suggestion = recipeState.resizeSuggestion;
        resize.textContent = 'Increase grid to ' + suggestion.cols + ' x ' + suggestion.rows;
        resize.hidden = false;
        actions.hidden = false;
        return;
    }
    if (recipeState.emptyPlacement && recipeState.pad && (recipeState.pad.buttons || []).length) {
        clear.hidden = false;
        actions.hidden = false;
    }
}

function recipeOccupiedCells(pad) {
    const occupied = new Set();
    (pad.buttons || []).forEach(function (button) {
        const colSpan = button.col_span || 1;
        const rowSpan = button.row_span || 1;
        for (let row = button.row; row < button.row + rowSpan; row++) {
            for (let col = button.col; col < button.col + colSpan; col++) occupied.add(col + ',' + row);
        }
    });
    return occupied;
}

function recipeRectangleFits(pad, occupied, col, row, colSpan, rowSpan) {
    if (col < 0 || row < 0 || col + colSpan > pad.cols || row + rowSpan > pad.rows) return false;
    for (let buttonRow = row; buttonRow < row + rowSpan; buttonRow++) {
        for (let buttonCol = col; buttonCol < col + colSpan; buttonCol++) {
            if (occupied.has(buttonCol + ',' + buttonRow)) return false;
        }
    }
    return true;
}

function recipeMarkRectangle(occupied, button) {
    for (let row = button.row; row < button.row + button.row_span; row++) {
        for (let col = button.col; col < button.col + button.col_span; col++) {
            occupied.add(col + ',' + row);
        }
    }
}

function recipeMinimumArea(button) {
    const minimum = RECIPE_SIZE_MIN_SPANS[button.size];
    if (button.shape === 'square') return minimum * minimum;
    if (button.shape === 'wide') return minimum;
    if (button.shape === 'tall') return minimum;
    if (button.shape === 'very_wide') return minimum + 1;
    return minimum + 2; // very_tall
}

function recipeMeetsSize(button, colSpan, rowSpan) {
    const minimum = RECIPE_SIZE_MIN_SPANS[button.size];
    if (button.shape === 'square') return colSpan >= minimum && rowSpan >= minimum;
    if (button.shape === 'wide' || button.shape === 'tall') return true;
    if (button.shape === 'very_wide') return colSpan >= minimum + 1;
    return rowSpan >= minimum + 2; // very_tall
}

function recipeResolveFixedLayout(layout, pad, originCol, originRow) {
    const occupied = recipeOccupiedCells(pad);
    const buttons = [];
    for (const button of layout.buttons) {
        const resolved = Object.assign({}, button, {
            col: originCol + button.col_offset,
            row: originRow + button.row_offset,
            col_span: button.col_span || 1,
            row_span: button.row_span || 1,
        });
        if (!recipeRectangleFits(pad, occupied, resolved.col, resolved.row, resolved.col_span, resolved.row_span)) return null;
        recipeMarkRectangle(occupied, resolved);
        buttons.push(resolved);
    }
    return buttons;
}

function recipeResolveFlowLayout(layout, pad, originCol, originRow, buttonSizes) {
    if (!buttonSizes) return null;
    const occupied = recipeOccupiedCells(pad);
    const buttons = [];
    const horizontal = layout.flow === 'row';
    let cursor = horizontal ? originRow * pad.cols + originCol : originCol * pad.rows + originRow;

    for (let buttonIndex = 0; buttonIndex < layout.buttons.length; buttonIndex++) {
        const button = layout.buttons[buttonIndex];
        let best = null;
        for (let row = 0; row < pad.rows; row++) {
            for (let col = 0; col < pad.cols; col++) {
                const order = horizontal ? row * pad.cols + col : col * pad.rows + row;
                for (let colSpan = 1; colSpan <= pad.cols - col; colSpan++) {
                    for (let rowSpan = 1; rowSpan <= pad.rows - row; rowSpan++) {
                        if ((button.shape === 'wide' || button.shape === 'very_wide') && rowSpan !== 1) continue;
                        if ((button.shape === 'tall' || button.shape === 'very_tall') && colSpan !== 1) continue;
                        if ((buttonIndex === 0 && (col !== originCol || row !== originRow)) ||
                            (buttonIndex > 0 && order < cursor)) continue;
                        if (!recipeMeetsSize(button, colSpan, rowSpan) ||
                            !recipeRectangleFits(pad, occupied, col, row, colSpan, rowSpan)) continue;
                        const width = buttonSizes.button_w * colSpan + buttonSizes.gap * (colSpan - 1);
                        const height = buttonSizes.button_h * rowSpan + buttonSizes.gap * (rowSpan - 1);
                        const shapeError = Math.abs(Math.log((width / height) / RECIPE_SHAPES[button.shape]));
                        const areaError = (colSpan * rowSpan) - recipeMinimumArea(button);
                        const score = shapeError + areaError * 0.15;
                        const candidate = { col: col, row: row, col_span: colSpan, row_span: rowSpan, score: score, shapeError: shapeError, areaError: areaError, order: order };
                        if (!best || candidate.score < best.score ||
                            (candidate.score === best.score && candidate.order < best.order)) best = candidate;
                    }
                }
            }
        }
        if (!best) return null;
        const resolved = Object.assign({}, button, best);
        recipeMarkRectangle(occupied, resolved);
        buttons.push(resolved);
        cursor = best.order + 1;
    }
    return buttons;
}

function recipeResolveLayout(layout, pad, originCol, originRow, buttonSizes) {
    return recipeIsFlowLayout(layout)
        ? recipeResolveFlowLayout(layout, pad, originCol, originRow, buttonSizes)
        : recipeResolveFixedLayout(layout, pad, originCol, originRow);
}

function recipeFindPlacement(layout, pad, buttonSizes) {
    for (let row = 0; row < pad.rows; row++) {
        for (let col = 0; col < pad.cols; col++) {
            const buttons = recipeResolveLayout(layout, pad, col, row, buttonSizes);
            if (buttons) return { col: col, row: row };
        }
    }
    return null;
}

function recipeGridLimits() {
    return {
        cols: (deviceInfoCache && deviceInfoCache.max_grid_cols) || 8,
        rows: (deviceInfoCache && deviceInfoCache.max_grid_rows) || 8,
    };
}

async function recipeFindMinimumResize(layout, pad) {
    const limits = recipeGridLimits();
    const candidates = [];
    for (let cols = pad.cols; cols <= limits.cols; cols++) {
        for (let rows = pad.rows; rows <= limits.rows; rows++) {
            if (cols === pad.cols && rows === pad.rows) continue;
            candidates.push({ cols: cols, rows: rows, increase: cols - pad.cols + rows - pad.rows });
        }
    }
    candidates.sort(function (left, right) {
        return left.increase - right.increase ||
            (left.rows - pad.rows) - (right.rows - pad.rows) ||
            (left.cols - pad.cols) - (right.cols - pad.cols);
    });
    for (const candidate of candidates) {
        const buttonSizes = await padGetButtonSizes(candidate.cols, candidate.rows);
        const emptyPad = Object.assign({}, pad, { cols: candidate.cols, rows: candidate.rows, buttons: [] });
        const placement = recipeFindPlacement(layout, emptyPad, buttonSizes);
        if (placement) return Object.assign(candidate, { buttonSizes: buttonSizes });
    }
    return null;
}

function recipeCanPlace(col, row) {
    if (!recipeState.pad || !recipeState.selected) return null;
    return recipeResolveLayout(recipeState.selected.layout, recipeState.pad, col, row, recipeState.buttonSizes);
}

function recipePlacementSummary(buttons) {
    if (!buttons || !buttons.length) return '';
    let minCol = Infinity, minRow = Infinity, maxCol = 0, maxRow = 0;
    buttons.forEach(function (button) {
        minCol = Math.min(minCol, button.col);
        minRow = Math.min(minRow, button.row);
        maxCol = Math.max(maxCol, button.col + button.col_span - 1);
        maxRow = Math.max(maxRow, button.row + button.row_span - 1);
    });
    return 'Adds ' + buttons.length + ' button' + (buttons.length === 1 ? '' : 's') +
        ' in columns ' + (minCol + 1) + '-' + (maxCol + 1) +
        ', rows ' + (minRow + 1) + '-' + (maxRow + 1) + '.';
}

function recipeRenderPlacement() {
    const grid = document.getElementById('recipe-placement-grid');
    const install = document.getElementById('recipe-install-btn');
    if (!grid || !install) return;
    grid.innerHTML = '';
    install.disabled = !recipeState.placement;
    const pad = recipeState.pad;
    if (!pad) return;
    grid.style.gridTemplateColumns = 'repeat(' + pad.cols + ', 1fr)';
    grid.style.gridTemplateRows = 'repeat(' + pad.rows + ', 1fr)';
    if (deviceInfoCache && deviceInfoCache.display_coord_width && deviceInfoCache.display_coord_height) {
        grid.style.aspectRatio = deviceInfoCache.display_coord_width + ' / ' + deviceInfoCache.display_coord_height;
    } else if (recipeState.buttonSizes && recipeState.buttonSizes.display_w && recipeState.buttonSizes.display_h) {
        grid.style.aspectRatio = recipeState.buttonSizes.display_w + ' / ' + recipeState.buttonSizes.display_h;
    }
    const occupied = recipeOccupiedCells(pad);
    const selectedButtons = recipeState.placement
        ? recipeCanPlace(recipeState.placement.col, recipeState.placement.row) : null;
    const selectedCells = new Set();
    (selectedButtons || []).forEach(function (button) {
        for (let row = button.row; row < button.row + button.row_span; row++) {
            for (let col = button.col; col < button.col + button.col_span; col++) selectedCells.add(col + ',' + row);
        }
    });
    let validCount = 0;
    for (let row = 0; row < pad.rows; row++) {
        for (let col = 0; col < pad.cols; col++) {
            const cell = document.createElement('button');
            cell.type = 'button';
            cell.className = 'recipe-placement-cell';
            const resolved = recipeCanPlace(col, row);
            const valid = !!resolved;
            if (occupied.has(col + ',' + row)) cell.classList.add('occupied');
            if (valid) { cell.classList.add('available'); validCount++; }
            if (selectedCells.has(col + ',' + row)) cell.classList.add('selected');
            cell.disabled = !valid;
            cell.title = valid ? 'Place recipe over this cell' : 'Recipe does not fit over this cell';
            cell.addEventListener('click', function () {
                recipeState.placement = { col: col, row: row };
                document.getElementById('recipe-placement-status').textContent = recipePlacementSummary(resolved);
                recipeRenderPlacement();
            });
            grid.appendChild(cell);
        }
    }
    if (!recipeState.placement && validCount === 0) {
        if (recipeState.resizeSuggestion) {
            document.getElementById('recipe-placement-status').textContent = 'This recipe needs a larger grid.';
        } else if (recipeState.emptyPlacement && (pad.buttons || []).length) {
            document.getElementById('recipe-placement-status').textContent = 'Existing buttons occupy every position where this recipe fits.';
        } else {
            document.getElementById('recipe-placement-status').textContent = 'This recipe cannot fit on this pad.';
        }
    }
    recipeRenderRecoveryActions(validCount);
}

function recipeApplyResizeSuggestion() {
    const suggestion = recipeState.resizeSuggestion;
    if (!suggestion || !recipeState.pad) return;
    recipeState.pad.cols = suggestion.cols;
    recipeState.pad.rows = suggestion.rows;
    recipeState.buttonSizes = suggestion.buttonSizes;
    recipeState.placement = null;
    recipeState.resizeSuggestion = null;
    recipeState.emptyPlacement = recipeFindPlacement(
        recipeState.selected.layout,
        Object.assign({}, recipeState.pad, { buttons: [] }),
        recipeState.buttonSizes
    );
    document.getElementById('recipe-placement-status').textContent = 'Grid will increase when the recipe is installed. Select a free position.';
    recipeRenderPlacement();
}

async function recipeClearButtons() {
    if (!recipeState.pad || !recipeState.emptyPlacement || !recipeState.selected) return;
    const page = recipeState.pad.page + 1;
    if (!confirm('Clear Main buttons on Pad ' + page + '?')) return;
    try {
        const clearedPad = Object.assign({}, recipeState.pad, { buttons: [] });
        delete clearedPad.page;
        await padQueuePersistence({
            page: recipeState.pad.page,
            body: JSON.stringify(clearedPad),
            iconLayout: padCaptureIconLayout(),
            blankOnSave: Boolean(deviceInfoCache && deviceInfoCache.display_blank_on_save),
        });
        await recipeLoadPad();
        showMessage('Main buttons cleared. Select a position for the recipe.', 'success');
    } catch (error) {
        showMessage('Failed to clear buttons: ' + error.message, 'error');
    }
}

function recipeParameters() {
    const values = {};
    (recipeState.selected.parameters || []).forEach(function (parameter) {
        const input = document.getElementById('recipe-parameter-' + parameter.id);
        const raw = input ? input.value.trim() : '';
        if (!raw) recipeError(parameter.label + ' is required.');
        values[parameter.id] = parameter.type === 'number' ? Number(raw) : raw;
        if (parameter.type === 'number' && !Number.isFinite(values[parameter.id])) recipeError(parameter.label + ' must be a number.');
    });
    return values;
}

function recipeExpand(value, parameters) {
    if (Array.isArray(value)) return value.map(function (item) { return recipeExpand(item, parameters); });
    if (recipeIsObject(value)) {
        const result = {};
        Object.keys(value).forEach(function (key) { result[key] = recipeExpand(value[key], parameters); });
        return result;
    }
    if (typeof value !== 'string') return value;
    const exact = value.match(/^\$\{([a-z][a-z0-9_]*)\}$/);
    if (exact) {
        if (!(exact[1] in parameters)) recipeError('Unknown parameter ' + exact[1] + '.');
        return parameters[exact[1]];
    }
    return value.replace(/\$\{([a-z][a-z0-9_]*)\}/g, function (_, id) {
        if (!(id in parameters)) recipeError('Unknown parameter ' + id + '.');
        return String(parameters[id]);
    });
}

function recipeDeepMerge(current, patch) {
    if (!recipeIsObject(current) || !recipeIsObject(patch)) return patch;
    const merged = Object.assign({}, current);
    Object.keys(patch).forEach(function (key) {
        merged[key] = recipeIsObject(current[key]) && recipeIsObject(patch[key])
            ? recipeDeepMerge(current[key], patch[key])
            : patch[key];
    });
    return merged;
}

function recipeMergeBindings(existing, additions) {
    const merged = Object.assign({}, existing || {});
    Object.keys(additions || {}).forEach(function (name) {
        if (Object.prototype.hasOwnProperty.call(merged, name) && merged[name] !== additions[name]) {
            recipeError('Named binding "' + name + '" already has a different value.');
        }
        merged[name] = additions[name];
    });
    return merged;
}

function recipeProvision(recipe) {
    return recipe.provision || { components: recipe.components || {} };
}

function recipeValidateComponentActions(components) {
    for (const [id, fields] of [['timers', ['expire_actions']], ['alarms', ['on_ring', 'on_stop']]]) {
        const slots = components && components[id];
        if (!recipeIsObject(slots)) continue;
        for (const slot of Object.values(slots)) {
            if (!recipeIsObject(slot)) continue;
            for (const field of fields) {
                if (Object.prototype.hasOwnProperty.call(slot, field)) {
                    if (!Array.isArray(slot[field])) recipeError(id + ' ' + field + ' must be an array.');
                    if (slot[field].length > MAX_ACTIONS) recipeError(id + ' ' + field + ' has too many actions.');
                    padCheckImportedActionFormat({ action_format_version: 1, pad_actions: slot[field] });
                    if (id === 'alarms' && slot[field].some(function (action) {
                        const operation = actionEditorOperation(action.op);
                        return !operation || operation.alarm_hook_allowed !== true;
                    })) recipeError('Alarm hooks cannot use pausable operations.');
                }
            }
        }
    }
}

function recipeResolveFullRecipe(recipe, destinations, parameters) {
    const values = Object.assign({}, parameters);
    const used = new Set();
    const maxPads = (deviceInfoCache && deviceInfoCache.max_pads) || 8;
    recipe.pads.forEach(function (entry) {
        const page = destinations[entry.id];
        if (!Number.isInteger(page) || page < 0 || page >= maxPads || used.has(page)) {
            recipeError('Choose a distinct destination pad for "' + entry.id + '".');
        }
        used.add(page);
        values['pad_' + entry.id] = 'pad_' + page;
    });
    const expanded = recipeExpand(recipe, values);
    recipeValidateFullPads(expanded, recipeGridLimits(), (deviceInfoCache && deviceInfoCache.max_pad_buttons) || 64);
    expanded.pads.forEach(function (entry) { padCheckImportedActionFormat(entry.config); });
    recipeValidateComponentActions(recipeProvision(expanded).components);
    return expanded;
}

function recipeValidatePalette(palette) {
    if (!recipeIsObject(palette) || Object.keys(palette).length > 32 ||
        Object.entries(palette).some(function ([name, color]) {
            return !/^[a-z0-9_-]{1,24}$/.test(name) || typeof color !== 'string' || !/^#[0-9a-f]{6}$/i.test(color);
        })) {
        recipeError('Named colors require at most 32 names (1-24 lowercase letters, digits, _ or -) with #RRGGBB values.');
    }
}

async function recipeReadComponents(components) {
    const configs = {};
    const conflicts = [];
    let typographyChanged = false;
    for (const id of Object.keys(components || {})) {
        const response = await fetch('/api/component/' + encodeURIComponent(id) + '/config');
        if (!response.ok) recipeError('Failed to read ' + id + ': HTTP ' + response.status);
        const current = await response.json();
        if (id === 'named-colors') {
            recipeValidatePalette(components[id]);
            Object.keys(components[id]).forEach(function (name) {
                if (Object.prototype.hasOwnProperty.call(current, name) &&
                    current[name].toUpperCase() !== components[id][name].toUpperCase()) {
                    conflicts.push(name + ': ' + current[name] + ' -> ' + components[id][name]);
                }
            });
        }
        configs[id] = recipeDeepMerge(current, components[id]);
        if (id === 'fonts') typographyChanged = recipeTypographyChanged(current, configs[id]);
        if (id === 'named-colors') recipeValidatePalette(configs[id]);
    }
    return { configs: configs, conflicts: conflicts, typographyChanged: typographyChanged };
}

function recipeTypographyChanged(current, configured) {
    return ['default_font', 'base_text_size'].some(function (key) {
        return current[key] !== configured[key];
    });
}

function recipePaletteWarning(conflicts) {
    return conflicts.length ? 'Replace these shared named colors? Other pads using them will also change.\n' + conflicts.join('\n') : '';
}

async function recipeWriteComponent(id, config) {
    const response = await fetch('/api/component/' + encodeURIComponent(id) + '/config', {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(config),
    });
    if (!response.ok) recipeError('Failed to configure ' + id + ': HTTP ' + response.status);
}

async function recipeInstallFull() {
    recipeState.installing = true;
    recipeState.installationComplete = false;
    recipeState.installedPadPage = null;
    document.getElementById('recipe-post-install-actions').hidden = true;
    document.getElementById('recipe-progress').hidden = true;
    document.getElementById('recipe-inputs').disabled = true;
    let step = 'Checking recipe';
    try {
        const selected = recipeState.selected;
        if (!recipeSupports(selected)) recipeError('Device does not support this recipe.');
        const destinations = {};
        selected.pads.forEach(function (entry) {
            const value = document.getElementById('recipe-destination-' + entry.id).value;
            destinations[entry.id] = value === '' ? null : Number(value);
        });
        const recipe = recipeResolveFullRecipe(selected, destinations, recipeParameters());
        const provision = recipeProvision(recipe);
        const components = await recipeReadComponents(provision.components);
        const summary = recipe.pads.map(function (entry) {
            return (entry.config.name || entry.id) + ' -> Pad ' + (destinations[entry.id] + 1);
        }).join('\n');
        if (!confirm([
            'Replace these complete pads, including Main, Overlay, and all pad settings?\n' + summary,
            recipe.confirmation || '',
            recipePaletteWarning(components.conflicts),
        ].filter(Boolean).join('\n\n'))) return;
        const ids = Object.keys(components.configs);
        const progress = recipeSetProgress(
            (recipe.fonts && recipe.fonts.length ? ['Installing fonts...'] : [])
                .concat(ids.map(function (id) { return 'Configuring ' + id + '...'; }))
                .concat(recipe.pads.map(function (entry) { return 'Saving Pad ' + (destinations[entry.id] + 1) + '...'; }))
        );
        let progressIndex = 0;
        let rebootSuggested = components.typographyChanged;
        if (recipe.fonts && recipe.fonts.length) {
            step = 'Installing fonts';
            rebootSuggested = (await recipeInstallFonts(recipe.fonts)) || rebootSuggested;
            progress[progressIndex++].classList.add('complete');
        }
        for (const id of ids) {
            step = 'Configuring ' + id;
            await recipeWriteComponent(id, components.configs[id]);
            progress[progressIndex++].classList.add('complete');
        }
        for (const entry of recipe.pads) {
            step = 'Saving Pad ' + (destinations[entry.id] + 1);
            const prepared = await padPreparePageSave({
                page: destinations[entry.id],
                body: JSON.stringify(entry.config),
                iconLayout: padCaptureIconLayout(),
                blankOnSave: Boolean(deviceInfoCache && deviceInfoCache.display_blank_on_save),
            });
            await padQueuePreparedPersistence(prepared);
            progress[progressIndex++].classList.add('complete');
        }
        const select = document.getElementById('recipe-installed-pad-select');
        select.innerHTML = '';
        recipe.pads.forEach(function (entry) {
            const option = document.createElement('option');
            option.value = String(destinations[entry.id]);
            option.textContent = 'Pad ' + (destinations[entry.id] + 1) + ': ' + (entry.config.name || entry.id);
            select.appendChild(option);
        });
        select.onchange = function () { recipeState.installedPadPage = Number(select.value); };
        recipeState.installedPadPage = destinations[recipe.pads[0].id];
        recipeState.installationComplete = true;
        recipeRenderFollowup(recipe);
        document.getElementById('recipe-installed-pad-group').hidden = false;
        document.getElementById('recipe-post-install-actions').hidden = false;
        showMessage(recipe.name + ' installed', 'success');
        if (rebootSuggested) setPendingReboot();
    } catch (error) {
        showMessage('Recipe install failed at ' + step + ': ' + error.message +
            ' Completed changes remain. Fix the problem and apply again using the same destinations.', 'error');
    } finally {
        recipeState.installing = false;
        document.getElementById('recipe-inputs').disabled = false;
    }
}

function recipeSetProgress(steps) {
    const section = document.getElementById('recipe-progress');
    const list = document.getElementById('recipe-progress-list');
    document.getElementById('recipe-post-install-actions').hidden = true;
    document.getElementById('recipe-followup').hidden = true;
    section.hidden = false;
    list.innerHTML = '';
    return steps.map(function (text) {
        const item = document.createElement('li');
        item.textContent = text;
        list.appendChild(item);
        return item;
    });
}

function recipeRenderFollowup(recipe) {
    const section = document.getElementById('recipe-followup');
    const links = document.getElementById('recipe-followup-links');
    links.innerHTML = '';
    section.hidden = !recipe.post_install;
    if (!recipe.post_install) return;
    document.getElementById('recipe-followup-message').textContent = recipe.post_install.message;
    (recipe.post_install.links || []).forEach(function (link) {
        const anchor = document.createElement('a');
        anchor.className = 'btn btn-outline-secondary';
        anchor.textContent = link.label;
        anchor.href = '#' + link.fragment;
        links.appendChild(anchor);
    });
}

async function recipeShowInstalledPad() {
    if (!Number.isInteger(recipeState.installedPadPage)) return;
    const screenId = 'pad_' + recipeState.installedPadPage;
    try {
        const response = await fetch('/api/component/display/screen', {
            method: 'PUT',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ screen: screenId }),
        });
        if (!response.ok) throw new Error('HTTP ' + response.status);
        showMessage('Showing ' + screenId + ' on device', 'info');
    } catch (error) {
        showMessage('Failed to switch screen: ' + error.message, 'error');
    }
}

function recipeOpenInstalledPadEditor() {
    if (!recipeState.installationComplete || !Number.isInteger(recipeState.installedPadPage)) return;
    sessionStorage.setItem('esp32-macropad.recipe-pad-editor-page', String(recipeState.installedPadPage));
    window.location.hash = '#pad-editor';
}

async function recipeInstallFonts(fonts) {
    if (!fonts || !fonts.length) return false;
    let uploaded = false;
    const response = await fetch('/api/fonts/list');
    if (!response.ok) recipeError('Failed to list fonts: HTTP ' + response.status);
    const installed = await response.json();
    if (!Array.isArray(installed)) recipeError('Invalid font list.');
    const names = new Set(installed.map(function (font) { return font.name; }));
    for (const font of fonts) {
        if (names.has(font.name)) continue;
        const download = await fetch(font.url, { credentials: 'omit' });
        if (!download.ok) recipeError('Failed to download font ' + font.name + ': HTTP ' + download.status);
        const data = await download.blob();
        const upload = await fetch('/api/fonts/upload?name=' + encodeURIComponent(font.name), {
            method: 'POST', headers: { 'Content-Type': 'application/octet-stream' }, body: data,
        });
        if (!upload.ok) {
            const error = await upload.json().catch(function () { return {}; });
            recipeError('Failed to upload font ' + font.name + ': ' + (error.message || error.error || 'HTTP ' + upload.status));
        }
        names.add(font.name);
        uploaded = true;
    }
    return uploaded;
}

async function recipeInstall() {
    if (recipeState.installing || !recipeState.selected) return;
    if (recipeIsFull(recipeState.selected)) return recipeInstallFull();
    if (!recipeState.pad || !recipeState.placement) return;
    if (recipeState.selected.confirmation && !confirm(recipeState.selected.confirmation)) return;
    recipeState.installing = true;
    document.getElementById('recipe-inputs').disabled = true;
    let padSaved = false;
    let rebootSuggested = false;
    try {
        recipeState.installedPadPage = null;
        recipeState.installationComplete = false;
        if (!recipeSupports(recipeState.selected)) recipeError('Device does not support this recipe.');
        const parameters = Object.assign(recipeParameters(), { target_pad: 'pad_' + recipeState.pad.page });
        const recipe = recipeExpand(recipeState.selected, parameters);
        const provision = recipeProvision(recipe);
        const target = recipeState.pad;
        padCheckImportedActionFormat(target);
        const placement = recipeState.placement;
        const resolved = recipeResolveLayout(recipe.layout, target, placement.col, placement.row, recipeState.buttonSizes);
        if (!resolved) recipeError('The recipe no longer fits at the selected position.');
        const buttons = resolved.map(function (button) {
            const configured = Object.assign({}, button);
            delete configured.col_offset;
            delete configured.row_offset;
            delete configured.size;
            delete configured.shape;
            delete configured.score;
            delete configured.shapeError;
            delete configured.areaError;
            delete configured.order;
            return configured;
        });
        const maxButtons = Number(deviceInfoCache && deviceInfoCache.max_pad_buttons) || 64;
        const totalButtons = (target.buttons || []).length +
            (target.overlay_buttons || []).length + buttons.length;
        if (totalButtons > maxButtons)
            recipeError('This recipe would exceed the combined Main and Overlay button limit of ' + maxButtons + '.');
        const componentIds = Object.keys(provision.components || {});
        const components = await recipeReadComponents(provision.components);
        if (components.conflicts.length && !confirm(recipePaletteWarning(components.conflicts))) return;
        const progress = recipeSetProgress([
            'Adding ' + buttons.length + ' buttons...', 'Generating button icons...'
        ].concat(recipe.fonts && recipe.fonts.length ? ['Installing fonts...'] : []).concat([
            'Saving pad...'
        ]).concat(componentIds.map(function (id) { return 'Configuring ' + id + '...'; })));
        let progressIndex = 0;
        progress[progressIndex++].classList.add('complete');
        const savedPad = Object.assign({}, target, {
            action_format_version: 1,
            buttons: (target.buttons || []).concat(buttons),
            bindings: recipeMergeBindings(target.bindings, provision.pad && provision.pad.bindings),
        });
        delete savedPad.page;
        padCheckImportedActionFormat(savedPad);
        recipeValidateComponentActions(provision.components);
        const persistenceContext = {
            page: target.page,
            body: JSON.stringify(savedPad),
            iconLayout: padCaptureIconLayout(),
            blankOnSave: Boolean(deviceInfoCache && deviceInfoCache.display_blank_on_save),
        };
        const preparedPad = await padPreparePageSave(persistenceContext);
        progress[progressIndex++].classList.add('complete');
        if (recipe.fonts && recipe.fonts.length) {
            rebootSuggested = await recipeInstallFonts(recipe.fonts);
            progress[progressIndex++].classList.add('complete');
        }
        await padQueuePreparedPersistence(preparedPad);
        padSaved = true;
        progress[progressIndex++].classList.add('complete');
        for (const id of componentIds) {
            const currentResponse = await fetch('/api/component/' + encodeURIComponent(id) + '/config');
            if (!currentResponse.ok) throw new Error('Failed to read ' + id + ': HTTP ' + currentResponse.status);
            const currentConfig = await currentResponse.json();
            const componentConfig = recipeDeepMerge(currentConfig, provision.components[id]);
            await recipeWriteComponent(id, componentConfig);
            if (id === 'fonts' && recipeTypographyChanged(currentConfig, componentConfig)) rebootSuggested = true;
            progress[progressIndex++].classList.add('complete');
        }
        await recipeLoadPad();
        document.getElementById('recipe-placement-status').textContent = recipe.name + ' installed successfully.';
        showMessage(recipe.name + ' installed', 'success');
        recipeState.installedPadPage = target.page;
        recipeState.installationComplete = true;
        recipeRenderFollowup(recipe);
        document.getElementById('recipe-post-install-actions').hidden = false;
        if (rebootSuggested) setPendingReboot();
    } catch (error) {
        const list = document.getElementById('recipe-progress-list');
        if (list) {
            const item = document.createElement('li');
            item.className = 'failed';
            item.textContent = 'Failed: ' + error.message;
            list.appendChild(item);
        }
        showMessage('Recipe install failed: ' + error.message, 'error');
        if (padSaved) {
            showMessage('The pad was saved, but setup did not finish. Review the component settings before retrying.', 'error');
            await recipeLoadPad().catch(function () {});
        }
    } finally {
        recipeState.installing = false;
        document.getElementById('recipe-inputs').disabled = false;
    }
}

window.init_recipes_fragment = async function () {
    await getDeviceInfo();
    recipeState.selected = null;
    recipeState.pad = null;
    recipeState.placement = null;
    document.getElementById('recipe-detail').hidden = true;
    document.getElementById('recipe-progress').hidden = true;
    document.getElementById('recipe-install-btn').onclick = recipeInstall;
    document.getElementById('recipe-show-pad-btn').onclick = recipeShowInstalledPad;
    document.getElementById('recipe-open-pad-editor-btn').onclick = recipeOpenInstalledPadEditor;
    document.getElementById('recipe-resize-grid-btn').onclick = recipeApplyResizeSuggestion;
    document.getElementById('recipe-clear-buttons-btn').onclick = recipeClearButtons;
    document.getElementById('recipe-cancel-btn').onclick = function () {
        recipeState.selected = null;
        recipeState.placement = null;
        document.getElementById('recipe-detail').hidden = true;
    };
    try {
        await recipeLoadDeviceCatalog();
        recipeRenderCatalog();
    } catch (error) {
        showMessage('Recipe catalog rejected: ' + error.message, 'error');
        recipeState.catalog = { schema: RECIPE_CATALOG_SCHEMA, catalog_version: 'device', recipes: [] };
        recipeRenderCatalog();
    }
};

window.init_recipe_catalog_fragment = async function () {
    const input = document.getElementById('recipe-catalog-input');
    const status = document.getElementById('recipe-catalog-status');
    const setCatalog = async function () {
        const catalog = await recipeLoadDeviceCatalog();
        input.value = JSON.stringify(catalog, null, 2);
        status.textContent = catalog.recipes.length + ' recipe' + (catalog.recipes.length === 1 ? '' : 's') + ' in the device catalog.';
    };
    document.getElementById('recipe-catalog-save').onclick = async function () {
        try {
            const catalog = recipeLoadCatalogJson(input.value);
            const response = await fetch('/api/recipes/catalog', {
                method: 'POST', headers: { 'Content-Type': 'application/json' }, body: input.value,
            });
            if (!response.ok) throw new Error('Failed to save recipe catalog: HTTP ' + response.status);
            recipeState.catalog = catalog;
            status.textContent = 'Saved ' + catalog.recipes.length + ' recipe' + (catalog.recipes.length === 1 ? '' : 's') + ' to the device.';
            showMessage('Recipe catalog saved', 'success');
        } catch (error) {
            status.textContent = error.message;
            showMessage('Recipe catalog was not saved: ' + error.message, 'error');
        }
    };
    document.getElementById('recipe-catalog-revert').onclick = function () {
        setCatalog().catch(function (error) {
            status.textContent = error.message;
            showMessage(error.message, 'error');
        });
    };
    try { await setCatalog(); }
    catch (error) {
        status.textContent = error.message;
        showMessage(error.message, 'error');
    }
};
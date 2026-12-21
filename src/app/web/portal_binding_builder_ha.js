const _haBuilderDefaults = {
    query: '', entity: '', name: '', manual: false, path: '', customPath: false,
    mode: 'raw', decimals: 1, unit: '', fallback: '', formattingEdited: false,
    detail: null, rawOnly: false
};
const _haBuilder = { ..._haBuilderDefaults, controller: null, timer: null, generation: 0 };

function haBindingValidEntity(entity) {
    return entity.length < 96 && /^[a-z0-9_]+\.[a-z0-9_]+$/.test(entity);
}

function haBindingBuilderStop() {
    clearTimeout(_haBuilder.timer);
    _haBuilder.timer = null;
    if (_haBuilder.controller) _haBuilder.controller.abort();
    _haBuilder.controller = null;
    ++_haBuilder.generation;
}

function haBindingBuilderReset() {
    haBindingBuilderStop();
    Object.assign(_haBuilder, _haBuilderDefaults, {
        rawOnly: bindingValidationOptions.get(_bindingHelp.target)?.isWidgetBinding === true
    });
}

function haBindingBuilderHTML() {
    const b = _haBuilder;
    const esc = _bhEsc;
    return '<div id="ha-binding-builder">' +
        '<div class="binding-builder-step" aria-labelledby="ha-builder-choose-title">' +
        '<div class="binding-builder-step-heading"><span class="binding-builder-number" aria-hidden="true">1</span>' +
        '<h6 id="ha-builder-choose-title">Choose an entity</h6></div>' +
        '<div id="ha-builder-search-panel">' +
        '<div class="binding-builder-source-heading">' +
        '<label id="ha-builder-entity-label" for="ha-builder-entity">Search entities</label>' +
        '<span>or <button type="button" class="binding-docs-link" data-ha-manual></button></span></div>' +
        '<div class="binding-builder-source">' +
        '<input id="ha-builder-entity" class="form-control" type="text" maxlength="95" autocomplete="off" spellcheck="false" ' +
        'aria-describedby="ha-builder-help ha-builder-status" value="' + esc(b.query) + '">' +
        '<button type="button" class="binding-copy-btn binding-builder-primary" data-ha-use>Use entity</button></div>' +
        '<p id="ha-builder-help" class="binding-builder-note"></p>' +
        '<div id="ha-builder-suggestions" class="binding-builder-suggestions" aria-label="Entity suggestions"></div></div>' +
        '<div id="ha-builder-selection" class="binding-builder-selection" hidden>' +
        '<div class="binding-builder-selection-info"><span class="binding-docs-badge">Selected entity</span>' +
        '<strong id="ha-builder-selected-name"></strong><code id="ha-builder-selected-id"></code>' +
        '<span id="ha-builder-selected-state" class="binding-builder-note"></span></div>' +
        '<div class="binding-builder-selection-actions">' +
        '<button type="button" class="binding-copy-btn" data-ha-change>Change entity</button>' +
        '<button type="button" class="binding-docs-link" data-ha-refresh>Refresh details</button></div></div>' +
        '<p id="ha-builder-status" class="binding-builder-status" role="status" aria-live="polite" hidden></p></div>' +
        '<div class="binding-builder-step" data-ha-format-step aria-labelledby="ha-builder-format-title">' +
        '<div class="binding-builder-step-heading"><span class="binding-builder-number" aria-hidden="true">2</span>' +
        '<h6 id="ha-builder-format-title" tabindex="-1">' + (b.rawOnly ? 'Choose the value' : 'Format the value') + '</h6></div>' +
        '<p class="binding-builder-note" data-ha-format-pending>Choose an entity to see value and formatting options.</p>' +
        '<div data-ha-format-controls hidden>' +
        bindingBuilderFormatControlsHTML({
            idPrefix: 'ha-builder',
            dataPrefix: 'ha',
            mode: b.mode,
            decimals: b.decimals,
            unit: b.unit,
            fallback: b.fallback,
            extraFields: '<label for="ha-builder-value">Value<select id="ha-builder-value" class="form-control"></select></label>' +
                '<label for="ha-builder-path" data-ha-custom-path hidden>Custom path<input id="ha-builder-path" class="form-control" ' +
                'type="text" maxlength="127" placeholder="attributes.brightness" value="' + esc(b.path) + '"></label>',
            formatModes: [['raw', 'As received'], ['number', 'Number'], ['text', 'Text']],
            rawNote: b.rawOnly
                ? 'This field uses the raw value; formatting and units are omitted.'
                : 'Use As received for numeric widget inputs.'
        }) + '</div></div>' +
        '<div class="binding-builder-step binding-builder-step-result" data-ha-result-step aria-labelledby="ha-builder-result-title">' +
        '<div class="binding-builder-step-heading"><span class="binding-builder-number" aria-hidden="true">3</span>' +
        '<h6 id="ha-builder-result-title">Insert the binding</h6></div>' +
        '<div id="ha-builder-output"></div></div></div>';
}

// A bounded, polled job keeps HA I/O off the web-server and display tasks.
async function haBindingLookup(params, signal) {
    const deadline = Date.now() + 12000;
    let job = null;
    while (Date.now() < deadline) {
        if (signal.aborted) throw new DOMException('Lookup cancelled', 'AbortError');
        const response = await fetch('/api/ha/lookup?' + (job == null ? params : 'job=' + job),
            { cache: 'no-store', signal });
        const payload = await response.json();
        if (response.status === 409 && job == null) {
            await new Promise(resolve => setTimeout(resolve, 200));
            continue;
        }
        if (!response.ok) throw new Error(payload.error || 'Home Assistant lookup failed (HTTP ' + response.status + ').');
        if (response.status !== 202) return payload;
        if (!Number.isInteger(payload.job) || payload.job <= 0) throw new Error('Invalid HA lookup job response.');
        job = payload.job;
        await new Promise(resolve => setTimeout(resolve, 150));
    }
    throw new Error('Home Assistant lookup timed out. Retry or enter the entity ID manually.');
}

function _haBuilderStatus(root, message, kind = 'info') {
    const status = root.querySelector('#ha-builder-status');
    status.textContent = message;
    status.dataset.kind = kind;
    status.hidden = !message;
}

function _haBuilderPaths(root) {
    const b = _haBuilder;
    if (b.path && !b.customPath && !(b.detail && b.detail.paths.some(item => item.path === b.path))) b.customPath = true;
    root.querySelector('#ha-builder-value').innerHTML =
        '<option value="">State</option>' + (b.detail ? b.detail.paths : []).map(item =>
            '<option value="' + _bhEsc(item.path) + '">Attribute: ' +
            _bhEsc(item.path.replace(/^attributes\./, '')) + '</option>').join('') +
        '<option value="custom">Custom path...</option>';
    root.querySelector('#ha-builder-value').value = b.customPath ? 'custom' : b.path;
}

function _haBuilderUpdate(root) {
    const b = _haBuilder;
    const mode = b.rawOnly ? 'raw' : b.mode;
    for (const key of ['mode', 'decimals']) {
        const select = root.querySelector('#ha-builder-' + key);
        if (select.value !== String(b[key])) {
            select.value = String(b[key]);
            if (typeof dropdownRefresh === 'function') dropdownRefresh(select);
        }
    }
    const chosen = !!b.entity;
    root.querySelector('#ha-builder-search-panel').hidden = chosen;
    root.querySelector('#ha-builder-selection').hidden = !chosen;
    root.querySelector('#ha-builder-entity-label').textContent = b.manual ? 'Entity ID' : 'Search entities';
    root.querySelector('#ha-builder-entity').placeholder = b.manual
        ? 'sensor.living_room_temperature' : 'Type at least 3 characters of an entity name';
    root.querySelector('[data-ha-use]').hidden = !b.manual;
    root.querySelector('#ha-builder-help').textContent = b.manual
        ? 'Enter the exact ID and choose Use entity. Details and a sample are optional.'
        : '';
    root.querySelector('#ha-builder-help').hidden = !b.manual;
    root.querySelector('[data-ha-manual]').textContent = b.manual ? 'search entities instead' : 'enter an entity ID manually';
    root.querySelector('[data-ha-format-pending]').hidden = chosen;
    root.querySelector('[data-ha-format-controls]').hidden = !chosen;
    root.querySelector('[data-ha-format-step]').classList.toggle('is-pending', !chosen);
    root.querySelector('[data-ha-result-step]').classList.toggle('is-pending', !chosen);
    root.querySelector('[data-ha-custom-path]').hidden = !b.customPath;
    root.querySelector('[data-ha-format-choice]').hidden = b.rawOnly;
    root.querySelector('[data-ha-number]').hidden = mode !== 'number';
    root.querySelectorAll('[data-ha-formatted]').forEach(element => { element.hidden = mode === 'raw'; });
    root.querySelector('[data-ha-raw-note]').hidden = mode !== 'raw';
    root.querySelector('#ha-builder-selected-name').textContent = b.name || 'Home Assistant entity';
    root.querySelector('#ha-builder-selected-id').textContent = b.entity;
    root.querySelector('#ha-builder-selected-state').textContent = b.detail
        ? 'Current state: ' + b.detail.state + (b.detail.unit ? ' ' + b.detail.unit : '') +
            (b.detail.state_truncated ? ' (truncated)' : '') : 'Details not fetched yet. You can already build the binding.';
    const output = root.querySelector('#ha-builder-output');
    if (!chosen) {
        output.innerHTML = '<p class="binding-builder-note">Choose an entity to build your binding.</p>';
        return;
    }
    try {
        if (b.customPath && !b.path.trim()) throw new Error('Enter a custom path, or choose State.');
        if (new TextEncoder().encode(b.path).length >= 128) throw new Error('The path must be shorter than 128 UTF-8 bytes.');
        const suffix = b.rawOnly ? '' : bindingBuilderUnitSuffix(b.unit);
        const format = bindingBuilderFormat(mode, b.decimals, suffix);
        const token = bindingBuilderToken('ha', b.entity, b.path, format, b.fallback);
        const detail = b.detail;
        const path = b.path === '.' || !b.path ? 'state' : b.path;
        const attribute = detail ? detail.paths.find(p => p.path === path) : null;
        const raw = detail ? path === 'state' ? detail.state : attribute ? attribute.value : null : null;
        const unavailable = detail && ['unknown', 'unavailable'].includes(detail.state);
        const sample = unavailable ? (b.fallback || '---') : bindingBuilderSample(raw, mode, b.decimals, suffix);
        const truncated = detail && (path === 'state' ? detail.state_truncated : attribute && attribute.truncated);
        output.innerHTML = bindingBuilderResultHTML(token, sample, {
            truncated,
            message: detail
                ? 'No sample for this path; it may be missing or outside lookup limits.'
                : 'Sample unavailable. You can still copy or insert the binding.'
        });
    } catch (error) {
        output.innerHTML = bindingBuilderErrorHTML(error.message);
    }
}

function _haBuilderSuggestFormat(detail) {
    const b = _haBuilder;
    if (b.rawOnly || b.formattingEdited || !['', '.', 'state'].includes(b.path) ||
        detail.state_truncated || !bindingBuilderIsNumeric(detail.state)) return '';
    const unit = typeof detail.unit === 'string' ? detail.unit.trim() : '';
    try {
        const format = bindingBuilderFormat('number', 1, bindingBuilderUnitSuffix(unit));
        bindingBuilderToken('ha', b.entity, b.path, format, b.fallback);
        b.mode = 'number';
        b.decimals = 1;
        b.unit = unit;
        return '';
    } catch (error) {
        return 'Automatic formatting was skipped: ' + error.message + ' You can choose formatting manually.';
    }
}

async function _haBuilderLookup(root, entity, suggestFormat = false) {
    haBindingBuilderStop();
    const generation = _haBuilder.generation;
    const value = entity ? _haBuilder.entity : _haBuilder.query.trim();
    const suggestions = root.querySelector('#ha-builder-suggestions');
    suggestions.innerHTML = '';
    const controller = new AbortController();
    _haBuilder.controller = controller;
    let timedOut = false;
    const timeout = setTimeout(() => { timedOut = true; controller.abort(); }, 15000);
    _haBuilderStatus(root, entity ? 'Fetching attributes and a sample...' : 'Searching Home Assistant...');
    try {
        const payload = await haBindingLookup((entity ? 'entity=' : 'query=') + encodeURIComponent(value), controller.signal);
        if (generation !== _haBuilder.generation || !root.isConnected) return;
        if (entity) {
            if (payload.entity_id !== value || typeof payload.state !== 'string' || !Array.isArray(payload.paths)) {
                throw new Error('Invalid HA entity details.');
            }
            _haBuilder.detail = payload;
            const friendlyName = payload.paths.find(item => item.path === 'attributes.friendly_name');
            if (friendlyName) _haBuilder.name = friendlyName.value;
            const formatNote = suggestFormat ? _haBuilderSuggestFormat(payload) : '';
            root.querySelector('#ha-builder-unit').value = _haBuilder.unit;
            _haBuilderPaths(root);
            _haBuilderStatus(root, [formatNote, payload.more
                ? 'Some attribute suggestions are omitted. Use Custom path for other values.' : ''].filter(Boolean).join(' '));
            _haBuilderUpdate(root);
        } else {
            if (!Array.isArray(payload.entities)) throw new Error('Invalid HA entity suggestions.');
            suggestions.innerHTML = payload.entities.map(item =>
                '<button type="button" class="binding-builder-suggestion" data-ha-entity="' + _bhEsc(item.entity_id) +
                '" data-ha-name="' + _bhEsc(item.name) + '">' +
                '<span class="binding-builder-suggestion-info"><strong>' + _bhEsc(item.name) +
                '</strong><code>' + _bhEsc(item.entity_id) + '</code></span>' +
                '<span class="binding-builder-suggestion-select">Select <span aria-hidden="true">&rarr;</span></span></button>').join('');
            _haBuilderStatus(root, payload.more ? 'Showing 20 matches. Keep typing to narrow the results.' :
                payload.entities.length ? '' : 'No matching entities. Try another name or enter an entity ID manually.');
        }
    } catch (error) {
        if (generation !== _haBuilder.generation || !root.isConnected) return;
        if (timedOut) _haBuilderStatus(root, 'Home Assistant lookup timed out. You can still enter an entity ID manually.', 'error');
        else if (error.name !== 'AbortError') _haBuilderStatus(root,
            error.message || 'Could not reach Home Assistant. You can still enter an entity ID manually.', 'error');
    } finally {
        clearTimeout(timeout);
    }
}

function _haBuilderChoose(root, entity, name = '') {
    if (!haBindingValidEntity(entity.trim())) {
        _haBuilderStatus(root, 'Enter an exact entity ID, such as sensor.living_room_temperature.', 'error');
        return;
    }
    haBindingBuilderStop();
    Object.assign(_haBuilder, {
        entity: entity.trim(), name, detail: null, path: '', customPath: false,
        mode: 'raw', decimals: 1, unit: '', formattingEdited: false
    });
    root.querySelector('#ha-builder-path').value = '';
    root.querySelector('#ha-builder-unit').value = '';
    _haBuilderPaths(root);
    _haBuilderUpdate(root);
    _haBuilderLookup(root, true, true);
    root.querySelector('#ha-builder-format-title').focus({ preventScroll: true });
}

function haBindingBuilderMount() {
    const root = document.getElementById('ha-binding-builder');
    if (!root) return;
    _haBuilderPaths(root);
    _haBuilderUpdate(root);
    const updateField = event => {
        const key = event.target.id.replace('ha-builder-', '');
        const b = _haBuilder;
        if (key === 'entity') {
            b.query = event.target.value;
            haBindingBuilderStop();
            root.querySelector('#ha-builder-suggestions').innerHTML = '';
            _haBuilderStatus(root, '');
            if (!b.manual && b.query.trim().length >= 3) {
                b.timer = setTimeout(() => _haBuilderLookup(root, false), 350);
            }
            return;
        }
        if (key === 'value') {
            b.customPath = event.target.value === 'custom';
            b.path = b.customPath ? '' : event.target.value;
            root.querySelector('#ha-builder-path').value = b.path;
        } else if (['path', 'mode', 'decimals', 'unit', 'fallback'].includes(key)) {
            b[key] = key === 'decimals' ? Number(event.target.value) : event.target.value;
        } else return;
        if (['value', 'path', 'mode', 'decimals', 'unit'].includes(key)) b.formattingEdited = true;
        if (key === 'value' || key === 'path') {
            b.unit = b.detail && ['', '.', 'state'].includes(b.path) ? b.detail.unit || '' : '';
            root.querySelector('#ha-builder-unit').value = b.unit;
        }
        _haBuilderUpdate(root);
        if (key === 'value' && b.customPath) root.querySelector('#ha-builder-path').focus();
    };
    root.addEventListener('input', updateField);
    root.addEventListener('change', event => {
        if (event.target.tagName === 'SELECT') updateField(event);
    });
    root.addEventListener('click', event => {
        const suggestion = event.target.closest('[data-ha-entity]');
        if (suggestion) _haBuilderChoose(root, suggestion.dataset.haEntity, suggestion.dataset.haName);
        else if (event.target.closest('[data-ha-use]')) _haBuilderChoose(root, _haBuilder.query);
        else if (event.target.closest('[data-ha-refresh]')) _haBuilderLookup(root, true);
        else if (event.target.closest('[data-ha-manual], [data-ha-change]')) {
            haBindingBuilderStop();
            if (event.target.closest('[data-ha-manual]')) _haBuilder.manual = !_haBuilder.manual;
            else Object.assign(_haBuilder, { entity: '', name: '', detail: null, path: '', customPath: false, unit: '' });
            _haBuilderStatus(root, '');
            root.querySelector('#ha-builder-suggestions').innerHTML = '';
            _haBuilderPaths(root);
            _haBuilderUpdate(root);
            const input = root.querySelector('#ha-builder-entity');
            input.focus();
            input.select();
        }
    });
    root.addEventListener('keydown', event => {
        if (event.target.id === 'ha-builder-entity' && event.key === 'Enter') {
            event.preventDefault();
            if (_haBuilder.manual || haBindingValidEntity(_haBuilder.query.trim())) _haBuilderChoose(root, _haBuilder.query);
            else {
                const first = root.querySelector('[data-ha-entity]');
                if (first) first.focus();
            }
        } else if (event.target.id === 'ha-builder-entity' && event.key === 'ArrowDown') {
            const first = root.querySelector('[data-ha-entity]');
            if (first) { event.preventDefault(); first.focus(); }
        } else if (event.target.closest('[data-ha-entity]') && ['ArrowDown', 'ArrowUp'].includes(event.key)) {
            const next = event.key === 'ArrowDown' ? event.target.nextElementSibling : event.target.previousElementSibling;
            if (next) { event.preventDefault(); next.focus(); }
        }
    });
}

function haBindingConfigured(config) {
    return config.caps?.ha_live === true &&
        !!config.ha_url?.trim() && config.ha_token_set === true;
}

BINDING_BUILDERS.push({
    id: 'ha',
    scheme: 'ha',
    label: 'HA',
    name: 'Home Assistant',
    description: 'Home Assistant entities and their attributes.',
    instructions: field => bindingValidationOptions.get(field)?.isWidgetBinding === true
        ? 'Choose your data, then use its raw value in your pad.'
        : 'Choose your data, adjust its appearance, then use it in your pad.',
    tooltip: 'Build a Home Assistant binding',
    configured: haBindingConfigured,
    availability: config => {
        if (!config.caps) return '';
        if (config.caps.ha_live !== true) {
            return 'Home Assistant live lookup is not available on this device. You can still enter an entity ID manually.';
        }
        if (!haBindingConfigured(config)) {
            return 'Configure Home Assistant to enable entity lookup. Manual entity IDs can still be used.';
        }
        return '';
    },
    render: haBindingBuilderHTML,
    mount: haBindingBuilderMount,
    reset: haBindingBuilderReset,
    stop: haBindingBuilderStop
});

function haButtonBuilderCandidate(detail, name) {
    const numeric = !detail.state_truncated && bindingBuilderIsNumeric(detail.state);
    const entityId = detail.entity_id;
    const domain = entityId.split('.', 1)[0];
    return {
        providerId: 'ha',
        sourceId: entityId,
        displayName: name || entityId,
        reference: { entity_id: entityId, name, detail },
        acquisitionState: ['unknown', 'unavailable'].includes(detail.state) ? 'unavailable' : 'received',
        sample: detail.state,
        sampleTruncated: !!detail.state_truncated,
        valueKind: numeric ? 'number' : 'text',
        ...(typeof detail.unit === 'string' ? { unit: detail.unit } : {}),
        formatModes: numeric || detail.unit ? ['raw', 'number', 'text'] : ['raw', 'text'],
        limits: { tokenBytes: 191, labelBytes: 191, formatBytes: 63, pathBytes: 127 },
        capabilities: {
            display: true,
            numericWidget: numeric,
            liveSampling: true,
            historyBackfill: window.__device_caps?.ha_history === true,
            control: ['light', 'switch'].includes(domain)
        },
        fields: [
            { path: '', displayName: 'State', sample: detail.state },
            ...(detail.paths || []).filter(field => field.path !== 'state' && !field.truncated).map(field => ({
                path: field.path, displayName: field.path.replace(/^attributes\./, ''),
                sample: field.value
            }))
        ]
    };
}

const haButtonBuilderProvider = {
    id: 'ha',
    name: 'Home Assistant',
    preferred: true,
    sourceLabel: 'Home Assistant entity',
    inputLimit: 95,
    searchPlaceholder: 'Search by name or enter an exact entity ID',
    searchHelp: 'Type at least 3 characters to search. An administrator token is required for search; other tokens can look up an exact entity ID.',
    useLabel: 'Use entity',
    invalidReferenceMessage: 'Enter an exact entity ID, such as sensor.living_room_temperature.',
    noResultsMessage: 'No matching entities. Try another name or enter an exact entity ID.',
    moreResultsMessage: 'Showing 20 matches. Keep typing to narrow the results.',
    controlOperation: 'ha.service.call',
    setupHref: '#ha-connection',
    supported: config => config.caps?.ha_live === true,
    availability(config) {
        if (config.caps?.ha_live !== true) {
            return 'Home Assistant live lookup is not available on this device.';
        }
        if (!haBindingConfigured(config)) {
            return 'Configure Home Assistant to search for entities.';
        }
        return '';
    },
    acceptsReference(value) {
        return haBindingValidEntity(value);
    },
    referenceFromInput(value) {
        return { entity_id: value };
    },
    async search(query, signal) {
        const payload = await haBindingLookup('query=' + encodeURIComponent(query), signal);
        if (!Array.isArray(payload.entities)) throw new Error('Invalid Home Assistant entity suggestions.');
        return {
            candidates: payload.entities.map(item => haButtonBuilderCandidate({
                entity_id: item.entity_id
            }, item.name)),
            more: !!payload.more
        };
    },
    async inspect(reference, signal) {
        const entityId = reference?.entity_id;
        if (!haBindingValidEntity(entityId || '')) throw new Error('Enter a valid Home Assistant entity ID.');
        const detail = await haBindingLookup('entity=' + encodeURIComponent(entityId), signal);
        if (detail.entity_id !== entityId || typeof detail.state !== 'string' || !Array.isArray(detail.paths)) {
            throw new Error('Invalid Home Assistant entity details.');
        }
        const name = detail.paths.find(path => path.path === 'attributes.friendly_name' && !path.truncated)?.value ||
            reference.name || entityId;
        return haButtonBuilderCandidate(detail, name);
    },
    selectField(candidate, path) {
        if (new TextEncoder().encode(path).length > 127 || /[;[\]|\0]/.test(path)) {
            throw new Error('Enter a dotted path of at most 127 UTF-8 bytes, without binding delimiters.');
        }
        const detail = candidate.reference.detail;
        const parent = haButtonBuilderCandidate(detail, candidate.reference.name);
        if (!path || path === 'state' || path === '.') return parent;
        const field = parent.fields.find(item => item.path === path);
        const available = parent.acquisitionState === 'received' && field?.sample !== undefined;
        const numeric = available && bindingBuilderIsNumeric(field.sample);
        const temperatureUnit = detail.entity_id.startsWith('climate.') &&
            ['attributes.current_temperature', 'attributes.temperature', 'attributes.target_temp_low',
                'attributes.target_temp_high', 'attributes.min_temp', 'attributes.max_temp',
                'attributes.target_temp_step'].includes(path)
            ? parent.fields.find(item => item.path === 'attributes.temperature_unit')?.sample : undefined;
        return {
            ...parent,
            sourceId: detail.entity_id + '|' + path,
            displayName: parent.displayName + ' / ' + path.replace(/^attributes\./, ''),
            reference: { ...parent.reference, path },
            sample: field?.sample,
            acquisitionState: available ? 'received' : 'unavailable',
            sampleTruncated: false,
            valueKind: numeric ? 'number' : 'text',
            unit: numeric && typeof temperatureUnit === 'string' ? temperatureUnit : undefined,
            formatModes: numeric ? ['raw', 'number', 'text'] : ['raw', 'text'],
            capabilities: {
                display: true, numericWidget: numeric, liveSampling: true,
                historyBackfill: false, control: false
            }
        };
    },
    buildBinding(candidate, { format = '', fallback = '' } = {}) {
        const entityId = candidate.reference.detail.entity_id;
        return bindingBuilderToken('ha', entityId, candidate.reference.path || '', format, fallback);
    },
    dispose() {},
    supportsHistory(candidate) {
        const state = candidate.sample;
        return candidate.capabilities.numericWidget ||
            (!candidate.sampleTruncated && ['unknown', 'unavailable'].includes(state) && !!candidate.unit);
    },
    historyBackfill(candidate) {
        if (!candidate.capabilities.historyBackfill || window.__device_caps?.ha_history !== true) return null;
        return { entity: candidate.reference.detail.entity_id };
    },
    buildHistoryFields(candidate, suffix) {
        const backfill = this.historyBackfill(candidate);
        if (!backfill) return {};
        return { ['widget_sparkline_ha_entity' + suffix]: backfill.entity };
    },
    validateHistoryFields(candidate, suffix, button, validateText) {
        const backfill = this.historyBackfill(candidate);
        if (backfill) validateText(button['widget_sparkline_ha_entity' + suffix], 63);
    },
    controlFields(candidate) {
        if (!candidate.capabilities.control) return [];
        const entityId = candidate.reference.detail.entity_id;
        return [
            { name: 'icon', label: 'Material Symbol name', type: 'text', maxlength: 28, required: true,
                default: entityId.startsWith('light.') ? 'lightbulb' : 'toggle_on',
                link: { label: 'Browse Material Symbols', href: 'https://fonts.google.com/icons' } },
            { name: 'on', label: 'On color', type: 'color', default: PAD_FIRMWARE_DEFAULTS.ha_on_color,
                error: 'Choose valid on and off colors.' },
            { name: 'off', label: 'Off color', type: 'color', default: PAD_FIRMWARE_DEFAULTS.ha_off_color,
                error: 'Choose valid on and off colors.' }
        ];
    },
    buildControl(candidate, options) {
        const entityId = candidate.reference.detail.entity_id;
        if (entityId.length >= 48) throw new Error('Entity IDs must be shorter than 48 characters for service actions.');
        if (!/^[a-z][a-z0-9_]{0,27}$/.test(options.icon)) throw new Error('Enter a Material Symbol name, such as lightbulb.');
        if (!padColorNormalizeLiteral(PAD_FIRMWARE_DEFAULTS.ha_unavailable_color)) {
            throw new Error('Home Assistant appearance defaults are unavailable. Reload the pad editor.');
        }
        const state = this.buildBinding(candidate, { format: '' });
        return {
            icon: { catalog_id: 'material-symbols:' + options.icon.replace(/_/g, '-'), kind: 'mono' },
            label_top_style: 'color:' + (padColorNormalizeLiteral(padGetEffectiveDefault('fg_color')) || '#FFFFFF'),
            fg_color: '[expr:' + state + '=="on"?"' + options.on + '":"' + options.off + '"|' +
                PAD_FIRMWARE_DEFAULTS.ha_unavailable_color + ']',
            actions: [{ op: 'ha.service.call', args: { entity_id: entityId, service: 'toggle', data_json: '' } }]
        };
    },
    buildToggleWidget(candidate) {
        const entityId = candidate.reference.detail.entity_id;
        if (!candidate.capabilities.control) throw new Error('Choose a controllable Home Assistant light or switch.');
        if (entityId.length >= 48) throw new Error('Entity IDs must be shorter than 48 characters for service actions.');
        return {
            widget_type: 'toggle',
            widget_data_binding: this.buildBinding(candidate, { format: '' }),
            actions: [{ op: 'ha.service.call', args: { entity_id: entityId, service: 'turn_on', data_json: '' } }],
            lp_actions: [{ op: 'ha.service.call', args: { entity_id: entityId, service: 'turn_off', data_json: '' } }]
        };
    }
};

BUTTON_BUILDER_PROVIDERS.push(haButtonBuilderProvider);

/**
 * @typedef {Object} ButtonBuilderSourceProvider
 * @property {string} id
 * @property {string} name
 * @property {(config: Object) => string} availability
 * @property {(config: Object) => boolean} [supported]
 * @property {(query: string) => boolean} acceptsReference
 * @property {(query: string) => Object} referenceFromInput
 * @property {(query: string, signal: AbortSignal, bindingOnly?: boolean) => Promise<{candidates: BindingSourceCandidate[], more: boolean}>} [search]
 * @property {(reference: Object, signal: AbortSignal, screen?: string) => Promise<BindingSourceCandidate>} [inspect]
 * @property {(reference: Object, signal: AbortSignal, screen?: string) => BindingSourceCandidate|Promise<BindingSourceCandidate>} [prepare]
 * @property {(reference: Object) => boolean} [requiresParameters]
 * @property {(candidate: BindingSourceCandidate, selection: Object) => string} buildBinding
 * @property {(candidate: BindingSourceCandidate, path: string) => BindingSourceCandidate} [selectField]
 * @property {(candidate: BindingSourceCandidate, options: Object, includeUnit: boolean) => string} [buildLabel]
 * @property {(candidate: BindingSourceCandidate) => boolean} [supportsHistory]
 * @property {(candidate: BindingSourceCandidate, suffix: string) => Object} [buildHistoryFields]
 * @property {(candidate: BindingSourceCandidate) => Object[]} [controlFields]
 * @property {(candidate: BindingSourceCandidate, options: Object) => Object} [buildControl]
 * @property {(candidate: BindingSourceCandidate) => Object} [buildToggleWidget]
 * @property {(candidate: BindingSourceCandidate) => void|Promise<void>} dispose
 * @property {(root: HTMLElement, reference: Object, onUse: (candidate: BindingSourceCandidate) => void, screen: string, selected?: BindingSourceCandidate, onChange?: () => void, rawOnly?: boolean) => (() => void)} [configureSelection]
 */

/**
 * @typedef {Object} BindingButtonScenario
 * @property {string} id
 * @property {(candidate: BindingSourceCandidate, runtime: Object) => boolean} available
 * @property {(candidate: BindingSourceCandidate, draft: Object) => Object[]} [fields]
 * @property {number|((options: Object) => number)} [aspectRatio] Suggested button width divided by height.
 * @property {(draft: Object) => Object} build Returns an ordinary, unsaved button object.
 */

let padButtonBuilderSession = null;

function bindingSourceSessionActive(session) {
    return session.picker ? !session.disposed : padButtonBuilderSession === session;
}

function bindingSourceProviders(config) {
    return BUTTON_BUILDER_PROVIDERS.filter(provider => !provider.supported || provider.supported(config));
}

function bindingSourceProviderOptions(config, name) {
    return bindingSourceProviders(config).map(provider => {
        const unavailable = provider.availability(config);
        return '<label' + (unavailable ? ' class="is-unconfigured"' : '') + '>' +
            '<input type="radio" name="' + _bhEsc(name) + '" data-bb-provider value="' +
            _bhEsc(provider.id) + '"><span>' + _bhEsc(provider.name) +
            (unavailable ? '<small>Setup needed</small>' : '') + '</span></label>';
    }).join('');
}

function bindingSourcePickerMount(session) {
    session.picker = true;
    const root = session.dialog;
    const search = root.querySelector('#button-builder-search');
    search.oninput = () => {
        padButtonBuilderStopLookup(session);
        root.querySelector('[data-bb-matches]').replaceChildren();
        root.querySelector('[data-bb-retry]').hidden = true;
        padButtonBuilderStatus('', false, session);
        if (session.provider?.search && (session.provider.listOnOpen || search.value.trim().length >= 3)) {
            session.timer = setTimeout(() => padButtonBuilderLookup(false, undefined, session), 300);
        }
    };
    search.onkeydown = event => {
        if (event.key === 'Enter') {
            event.preventDefault();
            if (session.provider.acceptsReference(search.value.trim())) {
                padButtonBuilderLookup(true, undefined, session);
            } else if (session.provider.search && search.value.trim().length >= 3) {
                padButtonBuilderLookup(false, undefined, session);
            }
        } else if (event.key === 'ArrowDown') {
            const first = root.querySelector('[data-bb-matches] button');
            if (first) { event.preventDefault(); first.focus(); }
        }
    };
    root.querySelector('[data-bb-matches]').onkeydown = event => {
        if (!['ArrowDown', 'ArrowUp'].includes(event.key)) return;
        const next = event.key === 'ArrowDown' ? event.target.nextElementSibling : event.target.previousElementSibling;
        if (next) { event.preventDefault(); next.focus(); }
    };
    root.querySelector('[data-bb-use]').onclick = () => padButtonBuilderLookup(true, undefined, session);
    root.querySelector('[data-bb-value-back]').onclick = () => {
        padButtonBuilderStopLookup(session);
        root.querySelector('[data-bb-catalog-search-panel]').hidden = false;
        padButtonBuilderStatus('', false, session);
        search.focus();
    };
    root.querySelector('[data-bb-provider-picker]').onchange = event => {
        if (event.target.matches('[data-bb-provider]')) {
            padButtonBuilderChooseProvider(event.target.value, session, false);
        }
    };
    root.querySelector('[data-bb-settings]').onclick = () => {
        if (session.onCandidate) expressionBuilderClose();
        else padButtonBuilderClose();
    };
    root.querySelector('[data-bb-confirm-value]').onclick = () => {
        try {
            const candidate = session.provider.selectField(session.pendingCandidate,
                root.querySelector('#button-builder-path').value);
            padButtonBuilderAcceptCandidate(session, candidate);
        } catch (error) {
            padButtonBuilderStatus(error.message, true, session);
        }
    };
    root.querySelector('[data-bb-picked-change]').onclick = () => {
        padButtonBuilderStopLookup(session);
        padButtonBuilderStatus('', false, session);
        root.querySelector('[data-bb-retry]').hidden = true;
        root.querySelector('[data-bb-provider-picker]').hidden = false;
        root.querySelector('[data-bb-picked]').hidden = true;
        root.querySelector('[data-bb-source]').hidden = false;
        root.querySelector('[data-bb-catalog-search-panel]').hidden = false;
        search.focus();
    };
    root.querySelector('[data-bb-continue]').onclick = () => {
        try {
            bindingSourceToken(session.picked, session.selection, session.rawOnly);
            const candidate = { ...session.picked, selection: { ...session.selection },
                automaticFormatting: session.automaticFormatting };
            if (!session.bindingOnly) padButtonBuilderAcceptCandidate(session, candidate, true);
        } catch (error) {
            padButtonBuilderStatus(error.message, true, session);
        }
    };
    return () => {
        session.disposed = true;
        padButtonBuilderStopLookup(session);
    };
}

function bindingSourcePickerSelect(session, candidate) {
    const root = session.dialog;
    root.querySelector('[data-bb-path-options]')?.remove();
    const previous = session.picked && {
        candidate: session.picked, selection: session.selection,
        automaticFormatting: session.automaticFormatting
    };
    const formatting = bindingSourceChangeFormatting(candidate, previous, session.rawOnly);
    session.picked = candidate;
    session.selection = candidate.selection ? bindingSourceSelection(candidate) : formatting.selection;
    session.automaticFormatting = candidate.automaticFormatting ?? (candidate.selection ? false : formatting.automaticFormatting);
    session.formattingMessage = candidate.selection ? '' : formatting.message;
    root.querySelector('[data-bb-source]').hidden = true;
    root.querySelector('[data-bb-provider-picker]').hidden = true;
    root.querySelector('[data-bb-picked]').hidden = false;
    root.querySelector('[data-bb-picked-name]').textContent = candidate.displayName;
    root.querySelector('[data-bb-picked-name]').tabIndex = -1;
    root.querySelector('[data-bb-picked-id]').textContent = candidate.sourceId;
    const modes = session.rawOnly ? ['raw'] : candidate.formatModes;
    root.querySelector('[data-bb-format]').innerHTML = bindingBuilderFormatControlsHTML({
        idPrefix: 'source-format', dataPrefix: 'source',
        inlineValidation: true,
        ...session.selection,
        formatModes: modes.map(mode => [mode, {
            raw: 'As received', number: 'Number', text: 'Text', integer: 'Whole number'
        }[mode]])
    });
    const mode = root.querySelector('#source-format-mode');
    mode.closest('label').hidden = modes.length < 2;
    root.querySelector('[data-bb-format] details').open = !!session.selection.fallback;
    const update = event => {
        if (event?.target.matches('#source-format-mode, #source-format-decimals, #source-format-unit')) {
            session.automaticFormatting = false;
        }
        const selection = session.selection;
        for (const key of ['mode', 'decimals', 'unit', 'fallback']) {
            selection[key] = root.querySelector('#source-format-' + key).value;
        }
        root.querySelector('[data-source-number]').hidden = selection.mode !== 'number' || session.rawOnly;
        root.querySelectorAll('[data-source-formatted]').forEach(node =>
            node.hidden = session.rawOnly || (node.tagName !== 'LABEL' && selection.mode === 'raw'));
        root.querySelector('[data-source-raw-note]').hidden = true;
        const next = root.querySelector('[data-bb-continue]');
        for (const name of ['format', 'fallback']) {
            root.querySelector('#source-format-' + name + '-error').textContent = '';
        }
        root.querySelectorAll('[data-bb-format] [aria-invalid]').forEach(node => node.removeAttribute('aria-invalid'));
        let errorField = 'fallback';
        try {
            if (/[;[\]|]/.test(selection.fallback)) {
                throw new Error('The fallback cannot contain binding delimiters (; [ ] |).');
            }
            errorField = 'format';
            padButtonBuilderRenderValuePreview(session, [{ ...candidate, selection }]);
            const customPath = root.querySelector('#button-builder-custom-path');
            next.disabled = !!customPath && customPath.value !== (candidate.reference.path || '');
            padButtonBuilderStatus(session.formattingMessage, false, session);
        } catch (error) {
            root.querySelector('[data-bb-picked-result]').replaceChildren();
            root.querySelector('#source-format-' + errorField + '-error').textContent = error.message;
            const name = errorField === 'fallback' ? 'fallback' :
                selection.mode === 'number' && (!Number.isInteger(Number(selection.decimals)) ||
                    Number(selection.decimals) < 0 || Number(selection.decimals) > 6) ? 'decimals' : 'unit';
            root.querySelector('#source-format-' + name).setAttribute('aria-invalid', 'true');
            next.disabled = true;
            padButtonBuilderStatus('', false, session);
        }
    };
    root.querySelector('[data-bb-format]').oninput = update;
    root.querySelector('[data-bb-format]').onchange = update;
    if (candidate.providerId === 'ha') {
        const values = document.createElement('details');
        values.dataset.bbPathOptions = '';
        values.className = 'be-path-options';
        values.open = true;
        const path = candidate.reference.path || '';
        const custom = !!path && !candidate.fields?.some(field => field.path === path);
        values.innerHTML = '<summary>Attribute or path</summary>' +
            '<div class="be-value-list" role="group" aria-label="Available values">' +
            bindingSourcePathsHTML(candidate, path, 'data-bb-value-path') + '</div>' +
            (candidate.reference.detail?.more ? '<p class="binding-builder-note">' +
                'Some values are omitted. Enter a custom path for other attributes.</p>' : '') +
            '<details class="be-custom-path"' + (custom ? ' open' : '') + '><summary>Custom path</summary>' +
            '<label class="be-path" for="button-builder-custom-path">Value / attribute path' +
            '<input id="button-builder-custom-path" class="form-control" maxlength="127" ' +
            'placeholder="State (default)" value="' + _bhEsc(path) + '" aria-describedby="button-builder-path-error">' +
            '<span class="be-field-error" id="button-builder-path-error" role="alert"></span></label>' +
            '<button type="button" class="btn btn-secondary" data-bb-custom-path>Use path</button></details>';
        const input = values.querySelector('#button-builder-custom-path');
        const choosePath = nextPath => {
            try {
                bindingSourcePickerSelect(session, session.provider.selectField(candidate, nextPath));
            } catch (error) {
                values.querySelector('#button-builder-path-error').textContent = error.message;
                input.setAttribute('aria-invalid', 'true');
                root.querySelector('[data-bb-continue]').disabled = true;
            }
        };
        values.querySelectorAll('[data-bb-value-path]').forEach(button => {
            button.onclick = () => choosePath(button.dataset.bbValuePath);
        });
        values.querySelector('[data-bb-custom-path]').onclick = () => choosePath(input.value);
        input.oninput = () => {
            values.querySelector('#button-builder-path-error').textContent = '';
            input.removeAttribute('aria-invalid');
            update();
        };
        input.onkeydown = event => {
            if (event.key === 'Enter') { event.preventDefault(); choosePath(input.value); }
        };
        root.querySelector('[data-bb-display]').before(values);
    }
    update();
    root.querySelector('[data-bb-picked-name]').focus({ preventScroll: true });
}

function padButtonBuilderRenderValuePreview(session, candidates) {
    const html = candidates.map(candidate => {
        const selection = candidate.selection || bindingSourceSelection(candidate);
        const token = bindingSourceToken(candidate, selection, session.rawOnly);
        const sample = bindingSourceSample(candidate, selection, session.rawOnly);
        const sampleLabel = candidate.sampleIsExample ? 'Sample value (example)' :
            candidate.providerId === 'ha' ? 'Lookup sample' : candidate.cached ? 'Sample value (cached)' : 'Sample value';
        return '<section class="bb-value-preview" aria-label="' + _bhEsc(candidate.displayName) + '">' +
            (candidates.length > 1 ? '<h3>' + _bhEsc(candidate.displayName) + '</h3>' : '') +
            '<div class="bb-generated"><span class="binding-builder-code-label">Display binding</span>' +
            '<pre><code>' + _bhEsc(token) + '</code></pre><span class="bb-bytes">' +
            new TextEncoder().encode(token).length + ' / 191 bytes</span></div>' +
            '<div class="binding-builder-sample"><span>' + sampleLabel + '</span><output aria-live="polite">' +
            _bhEsc(sample == null ? 'No sample available.' : sample === '' ? '(empty)' : sample) +
            '</output>' + (candidate.sampleTruncated ? '<small>Sample is truncated.</small>' : '') + '</div>' +
            '<p class="binding-builder-note">' + (candidate.sampleIsExample
                ? 'Illustrative value, not a current device reading.' : 'From source lookup, not a live device test.') +
            ' Display formatting does not change raw widget inputs.</p></section>';
    }).join('');
    session.dialog.querySelector('[data-bb-picked-result]').innerHTML = html;
}

function padButtonBuilderProvider(candidate) {
    const provider = BUTTON_BUILDER_PROVIDERS.find(item => item.id === candidate.providerId);
    if (!provider) throw new Error('The selected source provider is no longer available.');
    return provider;
}

function padButtonBuilderCandidateValueText(candidate) {
    const label = candidate.sampleIsExample ? 'Sample value (example): ' :
        candidate.providerId === 'ha' ? 'Lookup sample: ' : 'Sample value: ';
    if (candidate.acquisitionState === 'unavailable') return label + (candidate.selection?.fallback || '---');
    if (candidate.sample !== undefined) {
        return label + candidate.sample +
            (candidate.sampleTruncated ? ' (truncated sample)' : '');
    }
    if (candidate.exampleValue !== undefined) return 'Sample value (example): ' + candidate.exampleValue;
    return 'No sample available';
}

function padButtonBuilderBinding(source, format = '') {
    return padButtonBuilderProvider(source.candidate).buildBinding(source.candidate, { format, fallback: '' });
}

function padButtonBuilderSetScenario(session, builder, title = session.draft.sources[0].candidate.displayName,
    preserveOptions = false) {
    const draft = session.draft;
    const previousOptions = draft.options;
    session.scenario = builder;
    session.fields = [
        { name: 'title', label: 'Title', type: 'text', maxlength: 191, default: title },
        ...builder.fields(draft)
    ];
    draft.options = {
        ...Object.fromEntries(session.fields.map(field => [field.name, field.default])),
        ...(preserveOptions ? previousOptions : {}),
        title
    };
    if (builder.sourceFields) {
        draft.sources = draft.sources.map((source, index) =>
            padButtonBuilderSource(builder, source.candidate, index, source));
    }
}

function padButtonBuilderSource(builder, candidate, index, previous) {
    const source = {
        candidate,
        name: candidate.displayName,
        options: {}
    };
    const fields = builder?.sourceFields?.(source, index) || [];
    source.options = {
        ...Object.fromEntries(fields.map(field => [field.name, field.default])),
        ...Object.fromEntries(fields.filter(field => previous?.options[field.name] !== undefined)
            .map(field => [field.name, previous.options[field.name]])),
        ...builder?.sourceOptions?.(source, previous)
    };
    return source;
}

function padButtonBuilderRenderSelection() {
    const session = padButtonBuilderSession;
    const { candidate } = session.draft.sources[0];
    session.dialog.querySelector('[data-bb-name]').textContent = candidate.displayName;
    session.dialog.querySelector('[data-bb-id]').textContent = candidate.sourceId;
    const state = session.dialog.querySelector('[data-bb-state]');
    const valueText = padButtonBuilderCandidateValueText(candidate);
    state.textContent = valueText + (valueText ? bindingBuilderUnitSuffix(candidate.unit || '') : '');
    state.hidden = !valueText;
}

function padButtonBuilderValidateFields(session) {
    const draft = session.draft;
    padButtonBuilderValidateOptions(session.fields, draft.options);
    const sources = session.scenario.maxSources ? draft.sources : draft.sources.slice(0, 1);
    const maxSources = session.scenario.maxSources || 1;
    if (!sources.length || sources.length > maxSources) {
        throw new Error('Choose between 1 and ' + maxSources + ' values.');
    }
    sources.forEach((source, index) => {
        session.scenario.validateSource?.(source);
        padButtonBuilderValidateOptions(session.scenario.sourceFields?.(source, index) || [], source.options);
    });
}

function padButtonBuilderValidateOptions(fields, options) {
    for (const field of fields) {
        const value = options[field.name];
        const text = String(value ?? '');
        let valid = value !== undefined && value !== null && (!field.required || text.trim() !== '');
        if (field.type === 'number') {
            const number = Number(text);
            const step = field.step ?? 1;
            const steps = (number - (field.min ?? 0)) / Number(step);
            valid = valid && bindingBuilderIsNumeric(text) &&
                (field.min === undefined || number >= field.min) &&
                (field.max === undefined || number <= field.max) &&
                (step === 'any' || Math.abs(steps - Math.round(steps)) <=
                    Number.EPSILON * Math.max(1, Math.abs(steps)) * 4);
        } else if (field.type === 'select') {
            valid = valid && field.options.some(([option]) => String(option) === text);
        } else if (field.type === 'color') {
            valid = valid && /^#[0-9a-f]{6}$/i.test(text);
        } else if (field.type !== 'text') {
            throw new Error('Unsupported button builder field type: ' + field.type);
        }
        if (field.maxlength !== undefined) valid = valid && text.length <= field.maxlength;
        if (!valid) throw new Error(field.error || 'Enter a valid ' + field.label.toLowerCase() + '.');
    }
}

function padButtonBuilderCanCreate(col, row) {
    if (!Number.isInteger(col) || !Number.isInteger(row) || col < 0 || row < 0 ||
        col >= padState.cols || row >= padState.rows || padState.placingBlock ||
        padBuildOccupancySet().has(col + ',' + row)) return false;
    if (padWorkspace && padWorkspace.errors.has(padWorkspaceButtonKey(padState.selectedLayer, col, row))) return false;
    return !padState.templateButtons.some(button => padCanPlaceTemplateButton(button) &&
        col >= button.col && col < button.col + (button.col_span || 1) &&
        row >= button.row && row < button.row + (button.row_span || 1));
}

function padButtonBuilderColumnSpan(session) {
    const width = Number(deviceInfoCache?.display_coord_width);
    const height = Number(deviceInfoCache?.display_coord_height);
    const ratio = typeof session.scenario.aspectRatio === 'function'
        ? session.scenario.aspectRatio(session.draft.options) : session.scenario.aspectRatio;
    if (!Number.isFinite(width) || !Number.isFinite(height) || width <= 0 || height <= 0 ||
        !Number.isFinite(ratio) || ratio <= 0) return 1;
    const gap = Number(padGetEffectiveDefault('button_spacing_px')) || 0;
    const columns = padComputeAxisTrackSizes(padState.cols,
        padGetTrackAvailableSize('columns', width), gap, padState.columnWidthsPx);
    const rows = padComputeAxisTrackSizes(padState.rows,
        padGetTrackAvailableSize('rows', height), gap, padState.rowHeightsPx);
    if (!columns.valid || !rows.valid || !rows.sizes[session.row] ||
        columns.sizes.some(size => size <= 0)) return 1;
    const target = rows.sizes[session.row] * ratio;
    let span = 1;
    let spanWidth = columns.sizes[session.col];
    let distance = Math.abs(spanWidth - target);
    for (let col = session.col + 1; col < padState.cols; col++) {
        if (!padButtonBuilderCanCreate(col, session.row)) break;
        spanWidth += gap + columns.sizes[col];
        const nextDistance = Math.abs(spanWidth - target);
        if (nextDistance < distance) {
            distance = nextDistance;
            span = col - session.col + 1;
        }
    }
    return span;
}

function padButtonBuilderAfterSelect() {
    if (window.matchMedia('(max-width: 980px)').matches &&
        padButtonBuilderCanCreate(padState.editCol, padState.editRow)) {
        padWorkspace.root.classList.remove('pad-workspace-inspecting');
    }
}

function padButtonBuilderUpdateEntry() {
    const canvas = document.getElementById('pad-workspace-canvas');
    let actions = padWorkspace.root.querySelector('.pad-button-builders');
    if (!actions) {
        actions = document.createElement('div');
        actions.className = 'pad-button-builders';
        const button = document.createElement('button');
        button.type = 'button';
        button.className = 'pad-button-builder-entry';
        button.innerHTML = '<span>Build a button from a source ...</span>';
        button.onclick = padButtonBuilderOpen;
        actions.appendChild(button);
        const manual = document.createElement('button');
        manual.type = 'button';
        manual.className = 'pad-button-builder-manual';
        manual.textContent = 'Edit manually';
        manual.onclick = () => padWorkspaceSetScope('button');
        actions.appendChild(manual);
        canvas.parentElement.insertBefore(actions, canvas);
    }
    const show = padWorkspace.selected && padButtonBuilderCanCreate(padState.editCol, padState.editRow);
    Array.from(actions.children).forEach(button => { button.hidden = !show; });
}

function padButtonBuilderClose() {
    const session = padButtonBuilderSession;
    if (!session) return;
    session.disposed = true;
    padButtonBuilderStopLookup();
    session.draft.sources.forEach(padButtonBuilderDisposeSource);
    padColorPopoverClose();
    session.dialog.close();
    session.dialog.remove();
    padButtonBuilderSession = null;
    const cell = document.querySelector('#pad-grid .pad-cell-selected');
    const entry = padWorkspace.root.querySelector('.pad-button-builder-entry:not([hidden])');
    if (entry || cell) (entry || cell).focus();
}

function padButtonBuilderStatus(message, error = false, session = padButtonBuilderSession) {
    const status = session.dialog.querySelector('[data-bb-status]');
    status.textContent = message;
    status.hidden = !message;
    status.dataset.kind = error ? 'error' : 'info';
}

function padButtonBuilderDisposeSource(source) {
    if (!source) return;
    const provider = BUTTON_BUILDER_PROVIDERS.find(item => item.id === source.candidate.providerId);
    if (!provider?.dispose) return;
    try {
        const result = provider.dispose(source.candidate);
        if (result && typeof result.catch === 'function') {
            result.catch(error => console.error('Button source cleanup failed:', error));
        }
    } catch (error) {
        console.error('Button source cleanup failed:', error);
    }
}

function padButtonBuilderOpen() {
    if (padButtonBuilderSession || !padWorkspace || !padWorkspace.selected ||
        !padButtonBuilderCanCreate(padState.editCol, padState.editRow)) return;
    const dialog = document.createElement('dialog');
    dialog.className = 'pad-button-builder portal-form button-builder-dialog binding-dialog';
    dialog.dataset.stage = 'source';
    dialog.setAttribute('aria-labelledby', 'button-builder-title');
    dialog.innerHTML = `
        <header class="binding-dialog-header"><div><h2 id="button-builder-title">Build a button from...</h2></div>
        <button type="button" class="binding-dialog-close" data-bb-close aria-label="Close Button Builder">
            <svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true" focusable="false">
                <path d="M4 4l8 8M12 4l-8 8" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round"/>
            </svg>
        </button></header>
        <div class="pad-button-builder-body bb-layout">
          <div class="bb-workspace">
            <div class="be-section-heading" data-bb-source-heading><h3>Choose a value</h3>
                <button type="button" class="binding-docs-link" data-bb-back hidden>Back to button draft</button></div>
            ${bindingSourcePickerHTML()}
            <section data-bb-selection hidden class="binding-builder-selection">
                <div class="binding-builder-selection-info"><strong data-bb-name></strong><code data-bb-id></code>
                <span class="binding-builder-note" data-bb-state></span></div>
                <button type="button" class="binding-docs-link" data-bb-change>Edit value</button>
            </section>
            <div data-bb-design hidden>
                <fieldset class="pad-button-builder-choices"><legend>What should this button do?</legend>
                    <div data-bb-choices></div></fieldset>
                <h3>Customize</h3><div class="binding-builder-fields" data-bb-fields></div>
                <p class="binding-builder-note" data-bb-sampling role="status" hidden></p>
                <section data-bb-sources hidden aria-label="Button values"></section>
                <p class="binding-builder-note" data-bb-note></p>
            </div>
            <p class="binding-builder-status" data-bb-validation role="alert" data-kind="error" hidden></p>
          </div>
          <aside class="bb-inspector" aria-label="Selected value"><div data-bb-picked-result></div></aside>
        </div>
        <footer><span>Creates a draft. Save Pad to keep your changes.</span><div>
            <button type="button" class="btn btn-secondary" data-bb-cancel>Cancel</button>
            <button type="button" class="btn btn-primary" data-bb-create disabled>Create button</button></div></footer>`;
    padWorkspace.root.appendChild(dialog);
    const session = { dialog, page: padState.page, col: padState.editCol, row: padState.editRow,
        controller: null, timer: null, draft: { sources: [], options: {} } };
    padButtonBuilderSession = session;
    for (const selector of ['[data-bb-close]', '[data-bb-cancel]']) {
        dialog.querySelector(selector).onclick = padButtonBuilderClose;
    }
    dialog.oncancel = event => { event.preventDefault(); padButtonBuilderClose(); };
    dialog.onkeydown = event => {
        if (event.key === 'Escape') {
            event.preventDefault();
            event.stopPropagation();
            padButtonBuilderClose();
        }
    };
    bindingSourcePickerMount(session);
    dialog.querySelector('[data-bb-change]').onclick = () => padButtonBuilderPickSource(0);
    dialog.querySelector('[data-bb-back]').onclick = padButtonBuilderReturnToDraft;
    dialog.querySelector('[data-bb-create]').onclick = padButtonBuilderCreate;
    dialog.showModal();
    padButtonBuilderLoadConfig(session);
}

function padButtonBuilderPickSource(index) {
    const session = padButtonBuilderSession;
    padButtonBuilderStopLookup();
    padColorPopoverClose();
    session.sourceIndex = index;
    session.picked = null;
    session.selection = null;
    const dialog = session.dialog;
    dialog.dataset.stage = 'source';
    dialog.querySelector('#button-builder-title').textContent = 'Build a button from...';
    const search = dialog.querySelector('#button-builder-search');
    search.value = '';
    dialog.querySelector('[data-bb-matches]').replaceChildren();
    dialog.querySelector('[data-bb-retry]').hidden = true;
    dialog.querySelector('[data-bb-source]').hidden = false;
    dialog.querySelector('[data-bb-provider-picker]')?.removeAttribute('hidden');
    dialog.querySelector('[data-bb-design]').hidden = true;
    dialog.querySelector('[data-bb-source-heading]')?.removeAttribute('hidden');
    dialog.querySelector('[data-bb-back]')?.removeAttribute('hidden');
    dialog.querySelector('[data-bb-validation]').hidden = true;
    dialog.querySelector('[data-bb-picked-result]')?.replaceChildren();
    dialog.querySelector('[data-bb-picked]')?.setAttribute('hidden', '');
    dialog.querySelector('[data-bb-create]').disabled = true;
    if (session.config) padButtonBuilderChooseProvider(session.provider.id);
    const current = session.draft.sources[index]?.candidate;
    if (session.picker && current?.selection) {
        padButtonBuilderChooseProvider(current.providerId, session);
        bindingSourcePickerSelect(session, current);
        return;
    }
    padButtonBuilderStatus('Choose a source for value ' + (index + 1) + '.');
    search.focus();
}

function padButtonBuilderReturnToDraft() {
    const session = padButtonBuilderSession;
    padButtonBuilderStopLookup(session);
    padColorPopoverClose();
    delete session.sourceIndex;
    session.picked = null;
    session.selection = null;
    session.dialog.dataset.stage = 'design';
    session.dialog.querySelector('#button-builder-title').textContent = 'Customize your button';
    session.dialog.querySelector('[data-bb-source-heading]').hidden = true;
    session.dialog.querySelector('[data-bb-selection]').hidden = false;
    session.dialog.querySelector('[data-bb-design]').hidden = false;
    padButtonBuilderStatus('');
    padButtonBuilderRenderChoices();
    padButtonBuilderRenderFields();
    const source = session.dialog.querySelector('[data-bb-sources] .pad-button-builder-source-actions button');
    (source || session.dialog.querySelector('[data-bb-change]')).focus();
}

function padButtonBuilderStopLookup(session = padButtonBuilderSession) {
    clearTimeout(session.timer);
    if (session.controller) session.controller.abort();
    session.controller = null;
    session.stopConfiguration?.();
    session.stopConfiguration = null;
    session.dialog.querySelector('[data-bb-parameters]')?.setAttribute('hidden', '');
    delete session.pendingCandidate;
    const values = session.dialog.querySelector('[data-bb-value]');
    if (values) values.hidden = true;
}

function padButtonBuilderChooseProvider(id, session = padButtonBuilderSession, focusSearch = true) {
    padButtonBuilderStopLookup(session);
    const provider = BUTTON_BUILDER_PROVIDERS.find(item => item.id === id);
    if (!provider) throw new Error('Choose an available source provider.');
    session.provider = provider;
    const dialog = session.dialog;
    dialog.querySelectorAll('[data-bb-provider]').forEach(input => { input.checked = input.value === id; });
    const unavailable = provider.availability(session.config);
    const setup = dialog.querySelector('[data-bb-setup]');
    setup.hidden = !unavailable;
    dialog.querySelector('[data-bb-setup-message]').textContent = unavailable;
    const settings = dialog.querySelector('[data-bb-settings]');
    settings.hidden = !provider.setupHref;
    settings.href = provider.setupHref || '#';
    dialog.querySelector('[data-bb-source-label]').textContent = provider.sourceLabel || 'Source';
    const search = dialog.querySelector('#button-builder-search');
    search.value = '';
    search.maxLength = provider.inputLimit || 191;
    search.placeholder = provider.searchPlaceholder || 'Search or enter an exact value';
    dialog.querySelector('#button-builder-search-help').textContent =
        provider.searchHelp || 'Search for a value or enter its exact identifier.';
    dialog.querySelector('[data-bb-use]').textContent = provider.useLabel || 'Use value';
    dialog.querySelector('[data-bb-use]').hidden = !!provider.search;
    dialog.querySelector('[data-bb-catalog-search-panel]')?.removeAttribute('hidden');
    dialog.querySelector('[data-bb-picked]')?.setAttribute('hidden', '');
    dialog.querySelector('[data-bb-selection]')?.setAttribute('hidden', '');
    dialog.querySelector('#button-builder-search-help').hidden = true;
    dialog.querySelector('[data-bb-matches]').replaceChildren();
    dialog.querySelector('[data-bb-retry]').hidden = true;
    dialog.querySelector('[data-bb-source]').hidden = !!unavailable;
    padButtonBuilderStatus('', false, session);
    if (!unavailable) {
        if (focusSearch) search.focus();
        if (provider.listOnOpen) padButtonBuilderLookup(false, undefined, session);
    }
}

function padButtonBuilderOfferValues(session, candidate) {
    session.pendingCandidate = candidate;
    const dialog = session.dialog;
    const fields = candidate.fields || [];
    if (fields.length === 1 && !candidate.payloadTruncated) {
        padButtonBuilderAcceptCandidate(session, session.provider.selectField(candidate, fields[0].path));
        return;
    }
    const matches = dialog.querySelector('[data-bb-value-matches]');
    matches.replaceChildren();
    for (const field of fields) {
        const button = document.createElement('button');
        button.type = 'button';
        button.className = 'binding-builder-suggestion';
        button.innerHTML = '<span class="binding-builder-suggestion-info"><strong>' +
            _bhEsc(field.displayName) + '</strong><code>' +
            _bhEsc(mqttBindingVisibleSample(field.sample ?? '')) + '</code></span>';
        button.onclick = () => {
            try {
                padButtonBuilderAcceptCandidate(session, session.provider.selectField(candidate, field.path));
            } catch (error) { padButtonBuilderStatus(error.message, true, session); }
        };
        matches.appendChild(button);
    }
    dialog.querySelector('[data-bb-value]').hidden = false;
    dialog.querySelector('[data-bb-catalog-search-panel]').hidden = true;
    dialog.querySelector('[data-bb-value] details').hidden =
        candidate.payloadTruncated || candidate.malformedJson;
    dialog.querySelector('#button-builder-path').value = '';
    dialog.querySelector('[data-bb-value-note]').textContent = candidate.payloadTruncated
        ? 'The message is truncated. JSON fields are unavailable.' : '';
    padButtonBuilderStatus('', false, session);
}

async function padButtonBuilderLoadConfig(session = padButtonBuilderSession) {
    const retry = session.dialog.querySelector('[data-bb-retry]');
    retry.hidden = true;
    padButtonBuilderStatus('Loading sources...', false, session);
    const controller = new AbortController();
    session.controller = controller;
    const timeout = setTimeout(() => controller.abort(), 15000);
    try {
        const response = await fetch('/api/config', { cache: 'no-store', signal: controller.signal });
        if (!response.ok) throw new Error('Could not load source configuration (HTTP ' + response.status + ').');
        const config = await response.json();
        await window.portalLoadItemAssets('pad-editor');
        await _bhLoad();
        if (_bindingHelp.error) throw new Error(_bindingHelp.error);
        if (!bindingSourceSessionActive(session) || controller !== session.controller || controller.signal.aborted) return;
        const providers = bindingSourceProviders(config);
        const provider = providers.find(item => item.preferred && !item.availability(config)) ||
            providers.find(item => !item.availability(config)) || providers[0];
        if (!provider) {
            padButtonBuilderStatus('No sources are available. Use the binding reference or enter a binding manually.', true, session);
            return;
        }
        session.config = config;
        session.dialog.querySelector('[data-bb-provider-picker]').innerHTML =
            bindingSourceProviderOptions(config, session.bindingOnly ? 'binding-source-provider' : 'button-source-provider');
        const initial = providers.find(item => item.id === session.initialProvider);
        padButtonBuilderChooseProvider((initial || provider).id, session);
    } catch (error) {
        if (!bindingSourceSessionActive(session) || controller !== session.controller) return;
        padButtonBuilderStatus(controller.signal.aborted ? 'Source availability lookup timed out. Retry to continue.' : error.message, true, session);
        retry.hidden = false;
        retry.onclick = () => padButtonBuilderLoadConfig(session);
    } finally {
        clearTimeout(timeout);
        if (session.controller === controller) session.controller = null;
    }
}

async function padButtonBuilderLookup(exact, selected, session = padButtonBuilderSession, editParameters = false) {
    const dialog = session.dialog;
    const provider = session.provider;
    const query = dialog.querySelector('#button-builder-search').value.trim();
    padButtonBuilderStopLookup(session);
    const controller = new AbortController();
    session.controller = controller;
    dialog.querySelector('[data-bb-matches]').replaceChildren();
    const retry = dialog.querySelector('[data-bb-retry]');
    retry.hidden = true;
    const reference = selected?.reference || (exact && provider.acceptsReference(query)
        ? provider.referenceFromInput(query) : null);
    if (exact && !reference) {
        padButtonBuilderStatus(provider.invalidReferenceMessage || 'Enter a valid source identifier.', true, session);
        session.controller = null;
        return;
    }
    if (reference && provider.configureSelection &&
        (editParameters || !session.picker || provider.requiresParameters?.(reference))) {
        const root = dialog.querySelector('[data-bb-parameters]');
        root.hidden = false;
        const catalogSearchPanel = dialog.querySelector('[data-bb-catalog-search-panel]');
        if (catalogSearchPanel) catalogSearchPanel.hidden = true;
        session.stopConfiguration = provider.configureSelection(root, reference, candidate => {
            padButtonBuilderAcceptCandidate(session, candidate);
            session.stopConfiguration?.();
            session.stopConfiguration = null;
            root.hidden = true;
        }, session.page === undefined ? undefined : 'pad_' + session.page, selected, () => {
            padButtonBuilderStopLookup(session);
            if (catalogSearchPanel) catalogSearchPanel.hidden = false;
            padButtonBuilderLookup(false, undefined, session);
        }, session.rawOnly, { deferSample: !!session.onCandidate });
        session.controller = null;
        padButtonBuilderStatus('', false, session);
        return;
    }
    padButtonBuilderStatus(reference ? (provider.loadingMessage || 'Loading value...') : 'Searching...', false, session);
    const timeout = setTimeout(() => controller.abort(), 15000);
    try {
        const result = reference
            ? { candidate: await (session.picker && provider.prepare
                ? provider.prepare(reference, controller.signal,
                    session.page === undefined ? undefined : 'pad_' + session.page)
                : provider.inspect(reference, controller.signal)) }
            : await provider.search(query, controller.signal, session.bindingOnly);
        if (!bindingSourceSessionActive(session) || controller !== session.controller || controller.signal.aborted) {
            if (result.candidate) padButtonBuilderDisposeSource({ candidate: result.candidate });
            return;
        }
        if (result.candidate) {
            const candidate = result.candidate;
            if (provider.selectField && candidate.providerId !== 'ha') padButtonBuilderOfferValues(session, candidate);
            else padButtonBuilderAcceptCandidate(session, candidate);
        } else {
            if (!Array.isArray(result.candidates)) throw new Error('Invalid source suggestions.');
            for (const candidate of result.candidates) {
                const button = document.createElement('button');
                button.type = 'button';
                button.className = 'binding-builder-suggestion';
                button.innerHTML = '<span class="binding-builder-suggestion-info"><strong></strong><code></code></span>';
                button.querySelector('strong').textContent = candidate.displayName;
                button.querySelector('code').textContent = candidate.sourceId;
                button.onclick = () => padButtonBuilderLookup(true, candidate, session);
                dialog.querySelector('[data-bb-matches]').appendChild(button);
            }
            padButtonBuilderStatus(result.more ? (provider.moreResultsMessage || 'More results are available. Keep typing to narrow them.') :
                result.candidates.length ? '' : (provider.noResultsMessage || 'No matching values. Try another search.'), false, session);
        }
    } catch (error) {
        if (!bindingSourceSessionActive(session) || controller !== session.controller) return;
        padButtonBuilderStatus(controller.signal.aborted ? 'Source lookup timed out. Retry to continue.' : error.message, true, session);
        retry.hidden = false;
        retry.onclick = () => padButtonBuilderLookup(exact, selected, session);
    } finally {
        clearTimeout(timeout);
        if (session.controller === controller) session.controller = null;
    }
}

function padButtonBuilderAcceptCandidate(session, candidate, confirmed = false) {
    const dialog = session.dialog;
    if (candidate.providerId !== session.provider.id || !candidate.sourceId || !candidate.displayName ||
        !candidate.capabilities?.display) {
        throw new Error('The source provider returned an invalid candidate.');
    }
    if (session.onCandidate) {
        session.onCandidate(candidate);
        return;
    }
    if (session.picker && !confirmed) {
        bindingSourcePickerSelect(session, candidate);
        return;
    }
    if (session.sourceIndex !== undefined) {
        const index = session.sourceIndex;
        const draft = session.draft;
        if (draft.sources.some((source, other) => other !== index &&
            source.candidate.providerId === candidate.providerId &&
            source.candidate.sourceId === candidate.sourceId)) {
            throw new Error('This value is already included. Choose another value.');
        }
        const previous = draft.sources[index];
        const nextSource = padButtonBuilderSource(session.scenario, candidate, index, previous);
        const nextSources = [...draft.sources];
        nextSources[index] = nextSource;
        const nextDraft = { ...draft, sources: nextSources };
        const available = padButtonBuilders.filter(builder => builder.available(nextDraft, deviceInfoCache));
        const scenario = session.scenario?.available(nextDraft, deviceInfoCache) ? session.scenario :
            available.find(builder => builder.preferred) || available[0];
        if (!scenario) throw new Error('No button scenarios are available for this value.');
        scenario.validateSource?.(nextSource);
        draft.sources[index] = nextSource;
        if (previous && previous.candidate !== candidate) padButtonBuilderDisposeSource(previous);
        const titleEdited = draft.titleEdited ||
            (!!previous && draft.options.title !== previous.candidate.displayName);
        const title = titleEdited ? draft.options.title :
            (index === 0 ? candidate.displayName : draft.options.title);
        padButtonBuilderSetScenario(session, scenario, title, scenario === session.scenario);
        draft.titleEdited = titleEdited;
    } else {
        session.draft.sources = [padButtonBuilderSource(null, candidate, 0)];
        const available = padButtonBuilders.filter(builder => builder.available(session.draft, deviceInfoCache));
        const scenario = available.find(builder => builder.preferred) || available[0];
        if (!scenario) throw new Error('No button scenarios are available for this value.');
        padButtonBuilderSetScenario(session, scenario, candidate.displayName);
    }
    padButtonBuilderStopLookup(session);
    delete session.sourceIndex;
    dialog.querySelector('[data-bb-picked]')?.setAttribute('hidden', '');
    dialog.querySelector('[data-bb-source]').hidden = true;
    dialog.querySelector('[data-bb-provider-picker]')?.setAttribute('hidden', '');
    const setup = dialog.querySelector('[data-bb-setup]');
    if (setup) setup.hidden = true;
    dialog.querySelector('[data-bb-matches]').replaceChildren();
    dialog.querySelector('[data-bb-retry]').hidden = true;
    dialog.dataset.stage = 'design';
    dialog.querySelector('#button-builder-title').textContent = 'Customize your button';
    dialog.querySelector('[data-bb-source-heading]')?.setAttribute('hidden', '');
    dialog.querySelector('[data-bb-selection]').hidden = false;
    dialog.querySelector('[data-bb-design]').hidden = false;
    padButtonBuilderRenderChoices();
    padButtonBuilderRenderFields();
    const choices = dialog.querySelector('[data-bb-choices]');
    const focus = choices.closest('fieldset').hidden ? dialog.querySelector('[data-bb-fields] input') :
        dialog.querySelector('[data-bb-choices] input:checked');
    focus.focus();
    padButtonBuilderStatus('');
}

function padButtonBuilderRenderChoices() {
    const session = padButtonBuilderSession;
    const choices = session.dialog.querySelector('[data-bb-choices]');
    choices.replaceChildren();
    const available = padButtonBuilders.filter(item => item.available(session.draft, deviceInfoCache));
    choices.closest('fieldset').hidden = available.length === 1 && !!session.draft.sources[0].candidate.selection;
    for (const builder of available) {
        const label = document.createElement('label');
        const radio = document.createElement('input');
        radio.type = 'radio';
        radio.name = 'button-builder-scenario';
        radio.value = builder.id;
        radio.checked = builder === session.scenario;
        radio.onchange = () => {
            padButtonBuilderSetScenario(session, builder, session.draft.options.title);
            padButtonBuilderRenderFields();
        };
        const text = document.createElement('span');
        const heading = document.createElement('strong');
        heading.textContent = builder.label;
        const description = document.createElement('small');
        description.textContent = builder.description;
        text.append(heading, description);
        label.append(radio, text);
        choices.appendChild(label);
    }
}

function padButtonBuilderRenderFields() {
    const session = padButtonBuilderSession;
    const builder = session.scenario;
    const draft = session.draft;
    const fields = session.dialog.querySelector('[data-bb-fields]');
    padColorPopoverClose();
    fields.replaceChildren();
    session.nextFieldId = 0;
    padButtonBuilderRenderSelection();
    padButtonBuilderRenderOptions(fields, session.fields, draft.options);
    padButtonBuilderRenderSources();
    padButtonBuilderRenderValuePreview(session,
        (builder.maxSources ? draft.sources : draft.sources.slice(0, 1)).map(source => {
            if (source.candidate.selection) return source.candidate;
            return { ...source.candidate, selection: {
                ...bindingSourceSelection(source.candidate),
                decimals: source.options.decimals ?? draft.options.decimals ?? 1,
                unit: source.options.unit ?? draft.options.unit ?? source.candidate.unit ?? ''
            } };
        }));
    session.dialog.querySelector('[data-bb-note]').textContent = builder.note || '';
    padButtonBuilderUpdateValidation();
}

function padButtonBuilderRenderSources() {
    const session = padButtonBuilderSession;
    const sources = session.draft.sources;
    const host = session.dialog.querySelector('[data-bb-sources]');
    host.hidden = !session.scenario.maxSources;
    session.dialog.querySelector('[data-bb-selection]').hidden = !!session.scenario.maxSources;
    host.replaceChildren();
    if (!session.scenario.maxSources) return;
    const heading = document.createElement('h3');
    heading.textContent = 'Values';
    host.appendChild(heading);
    sources.forEach((source, index) => {
        const group = document.createElement('fieldset');
        group.className = 'pad-button-builder-source';
        const legend = document.createElement('legend');
        legend.textContent = 'Value ' + (index + 1) + ': ' + source.name;
        const entity = document.createElement('code');
        entity.textContent = source.candidate.sourceId;
        const state = document.createElement('p');
        state.className = 'binding-builder-note';
        const valueText = padButtonBuilderCandidateValueText(source.candidate);
        state.textContent = valueText + (valueText ? bindingBuilderUnitSuffix(source.candidate.unit || '') : '');
        state.hidden = !valueText;
        group.appendChild(legend);
        group.appendChild(entity);
        group.appendChild(state);
        const controls = document.createElement('div');
        controls.className = 'binding-builder-fields';
        padButtonBuilderRenderOptions(controls, session.scenario.sourceFields?.(source, index) || [], source.options);
        group.appendChild(controls);
        const actions = document.createElement('div');
        actions.className = 'pad-button-builder-source-actions';
        for (const [text, action] of [
            ['Edit value', () => padButtonBuilderPickSource(index)],
            ...(sources.length > 1 ? [['Remove value', () => {
                padColorPopoverClose();
                padButtonBuilderDisposeSource(sources.splice(index, 1)[0]);
                if (index === 0) {
                    padButtonBuilderRenderChoices();
                }
                padButtonBuilderRenderFields();
                session.dialog.querySelector('[data-bb-add-source]').focus();
            }]] : [])
        ]) {
            const button = document.createElement('button');
            button.type = 'button';
            button.className = 'btn btn-sm btn-secondary';
            button.textContent = text;
            button.onclick = action;
            actions.appendChild(button);
        }
        group.appendChild(actions);
        host.appendChild(group);
    });
    const add = document.createElement('button');
    add.type = 'button';
    add.className = 'btn btn-sm btn-secondary';
    add.textContent = 'Add another value';
    add.dataset.bbAddSource = '';
    add.disabled = sources.length >= session.scenario.maxSources;
    add.onclick = () => padButtonBuilderPickSource(sources.length);
    host.appendChild(add);
}

function padButtonBuilderRenderOptions(host, fields, options) {
    for (const field of fields) {
        const label = document.createElement('label');
        label.textContent = field.label;
        if (field.type === 'color') label.className = 'pad-button-builder-color';
        const input = document.createElement(field.type === 'select' ? 'select' : 'input');
        const id = 'button-builder-option-' + padButtonBuilderSession.nextFieldId++;
        input.id = id;
        input.dataset.bbOption = '';
        input.buttonBuilderField = field;
        input.buttonBuilderOptions = options;
        input.setAttribute('aria-describedby', id + '-error');
        label.htmlFor = id;
        input.className = field.type === 'color' ? 'bc-input' : 'form-control';
        for (const key of ['type', 'min', 'max', 'maxlength']) {
            if (field[key] !== undefined && !(key === 'type' && field.type === 'select')) input.setAttribute(key, field[key]);
        }
        for (const [value, text] of field.options || []) {
            const option = document.createElement('option');
            option.value = value;
            option.textContent = text;
            input.appendChild(option);
        }
        if (field.type === 'number') input.step = field.step || '1';
        input.required = !!field.required;
        input.name = field.name;
        input.value = options[field.name];
        input[field.type === 'select' ? 'onchange' : 'oninput'] = () => {
            options[field.name] = input.value;
            if (field.name === 'title') padButtonBuilderSession.draft.titleEdited = true;
            padButtonBuilderUpdateValidation();
        };
        if (field.type === 'color') {
            input.type = 'text';
            input.maxLength = 7;
            input.dataset.allowBindings = 'false';
            const container = document.createElement('span');
            container.className = 'bindable-color';
            const swatch = document.createElement('button');
            swatch.type = 'button';
            swatch.className = 'bc-swatch';
            swatch.setAttribute('aria-label', 'Choose ' + field.label.toLowerCase());
            container.append(swatch, input);
            label.appendChild(container);
            padInitBindableColor(container);
        } else {
            label.appendChild(input);
        }
        if (field.link) {
            const link = document.createElement('a');
            link.className = 'binding-builder-note';
            link.textContent = field.link.label;
            link.href = field.link.href;
            link.target = '_blank';
            link.rel = 'noopener noreferrer';
            label.appendChild(link);
        }
        const error = document.createElement('span');
        error.id = id + '-error';
        error.className = 'be-field-error';
        error.setAttribute('role', 'alert');
        label.appendChild(error);
        host.appendChild(label);
    }
}

function padButtonBuilderBuild(session) {
    padButtonBuilderValidateFields(session);
    const draft = session.draft;
    const button = { col: session.col, row: session.row, label_top: draft.options.title.trim(),
        ...session.scenario.build(draft) };
    for (const [key, value] of Object.entries(button)) {
        if (typeof value !== 'string') continue;
        if (['label_top', 'label_center', 'label_bottom'].includes(key)) {
            padButtonBuilderValidateText(value, 191);
        } else if (value.includes('[')) {
            const limit = /^widget_sparkline_current_label(?:_\d+)?$/.test(key) ? 63 : 191;
            padButtonBuilderValidateText(value, limit);
        }
    }
    session.scenario.validateOutput?.(draft, button);
    return button;
}

function padButtonBuilderValidateText(value, limit) {
    const text = value || '';
    if (new TextEncoder().encode(text).length > limit) throw new Error('Button text or binding exceeds the ' + limit + ' UTF-8 byte limit.');
    if (text.includes('[')) {
        const result = validateBinding(text);
        if (!result.valid) throw new Error(result.errors[0].message);
    }
}

function padButtonBuilderUpdateValidation() {
    const session = padButtonBuilderSession;
    const draft = session.draft;
    const validation = session.dialog.querySelector('[data-bb-validation]');
    const create = session.dialog.querySelector('[data-bb-create]');
    const sampling = session.dialog.querySelector('[data-bb-sampling]');
    let fieldInvalid = false;
    session.dialog.querySelectorAll('[data-bb-option]').forEach(input => {
        const error = session.dialog.querySelector('#' + input.id + '-error');
        error.textContent = '';
        input.removeAttribute('aria-invalid');
        try {
            padButtonBuilderValidateOptions([input.buttonBuilderField], input.buttonBuilderOptions);
        } catch (failure) {
            fieldInvalid = true;
            error.textContent = failure.message;
            input.setAttribute('aria-invalid', 'true');
        }
    });
    try {
        padButtonBuilderBuild(session);
        sampling.textContent = session.scenario.samplingNote?.(draft) || '';
        sampling.hidden = !sampling.textContent;
        validation.hidden = true;
        create.disabled = false;
    } catch (error) {
        sampling.textContent = '';
        sampling.hidden = true;
        validation.textContent = error.message;
        validation.hidden = fieldInvalid;
        create.disabled = true;
    }
}

function padButtonBuilderCreate() {
    const session = padButtonBuilderSession;
    let button;
    try {
        if (!session.draft.sources.length) throw new Error('Choose a source and load its details before creating a button.');
        if (session.sourceIndex !== undefined) throw new Error('Finish value selection before creating the button.');
        if (session.page !== padState.page || !padButtonBuilderCanCreate(session.col, session.row)) {
            throw new Error('This position is no longer empty. Cancel and select an empty position.');
        }
        button = padButtonBuilderBuild(session);
        const span = padButtonBuilderColumnSpan(session);
        if (span > 1) button.col_span = span;
    } catch (error) {
        const validation = session.dialog.querySelector('[data-bb-validation]');
        validation.textContent = error.message;
        validation.hidden = false;
        return;
    }
    padWorkspaceClearButton(session.col, session.row);
    padState.buttons.push(button);
    padUpdateButtonPreview(null, button);
    padMarkDirty();
    padButtonBuilderClose();
    padDialogOpen(button.col, button.row);
    showMessage('Button created. Save the pad to keep your changes.', 'success');
}

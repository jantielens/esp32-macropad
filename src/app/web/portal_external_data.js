const externalDataBuilderProvider = {
    id: 'external', name: 'External Data',
    sourceLabel: 'Source',
    searchPlaceholder: 'Filter configured sources',
    listOnOpen: true,
    setupHref: '#external-data',
    supported: config => Array.isArray(config.external_data),
    availability: config => config.external_data?.length ? '' : 'Configure an external data source first.',
    acceptsReference: () => false,
    referenceFromInput: () => null,
    async search(query, signal) {
        const response = await fetch('/api/config', { cache: 'no-store', signal });
        if (!response.ok) throw new Error('Could not load external sources.');
        const config = await response.json();
        if (!Array.isArray(config.external_data)) throw new Error('External data is unavailable.');
        const filter = query.trim().toLowerCase();
        return {
            candidates: config.external_data.filter(source => source.name.toLowerCase().includes(filter))
                .map(source => ({
                    displayName: source.name, sourceId: source.name,
                    reference: { source: source.name, state: source.state }
                })),
            more: false
        };
    },
    requiresParameters: () => true,
    configureSelection(root, reference, onUse, screen, selected, onChange, rawOnly, { deferSample = false } = {}) {
        let disposed = false;
        let controller = null;
        let generation = 0;
        const initialPath = selected?.reference.path || '';
        root.innerHTML = '<button type="button" class="binding-docs-link" data-ext-change>Change source</button>' +
            '<p>Source: <strong data-ext-name></strong></p>' +
            '<label for="external-builder-kind">Value<select id="external-builder-kind" class="form-control">' +
            '<option value="">JSON path</option><option value=".@state">State</option>' +
            '<option value=".@age">Age (seconds)</option><option value=".@next">Next refresh (seconds)</option>' +
            '<option value=".@duration">Last duration (ms)</option><option value=".@size">Response size (bytes)</option>' +
            '<option value=".@http_status">HTTP status</option><option value=".@error">Last error</option></select></label>' +
            '<label data-ext-path-label for="external-builder-path">JSON path<input id="external-builder-path" ' +
            'class="form-control" maxlength="47" placeholder="current.temperature"></label>' +
            '<p class="binding-builder-note" data-ext-path-help>Leave the path empty for the JSON root. Use dots for nested keys and array indices.</p>' +
            '<p class="binding-builder-note" data-ext-status role="status"></p>' +
            '<p class="binding-builder-note">' + (deferSample
                ? 'Choose the path here. Test the resulting binding in the Binding editor.'
                : 'Use value reads one cached source sample to offer suitable button types. Typing does not read values.') + '</p>' +
            '<button type="button" class="btn btn-primary" data-ext-use>Use value</button>';
        root.querySelector('[data-ext-name]').textContent = reference.source;
        const kind = root.querySelector('#external-builder-kind');
        const path = root.querySelector('#external-builder-path');
        const status = root.querySelector('[data-ext-status]');
        const use = root.querySelector('[data-ext-use]');
        if ([...kind.options].some(option => option.value && option.value === initialPath)) kind.value = initialPath;
        else path.value = initialPath;
        const currentPath = () => kind.value || path.value.trim();
        function token() {
            const value = currentPath();
            if (new TextEncoder().encode(value).length >= 48) throw new Error('The path must be shorter than 48 UTF-8 bytes.');
            return bindingBuilderToken('ext', reference.source, value, '', '__ext_missing_a__');
        }
        function update() {
            generation++;
            controller?.abort();
            controller = null;
            root.querySelector('[data-ext-path-label]').hidden = !!kind.value;
            root.querySelector('[data-ext-path-help]').hidden = !!kind.value;
            try {
                token();
            } catch (error) {
                status.textContent = error.message;
                use.disabled = true;
                return;
            }
            status.textContent = '';
            use.disabled = false;
        }
        kind.onchange = update;
        path.oninput = update;
        root.querySelector('[data-ext-change]').onclick = onChange;
        use.onclick = async () => {
            if (disposed || controller) return;
            const value = currentPath();
            const current = generation;
            let sample;
            let acquisitionState = 'not_required';
            const request = new AbortController();
            controller = request;
            let timeout;
            try {
                token();
                if (!deferSample) {
                    use.disabled = true;
                    status.textContent = 'Reading source sample...';
                    timeout = setTimeout(() => request.abort(), 15000);
                    const response = await fetch('/api/pad/resolve', {
                        method: 'POST', headers: { 'Content-Type': 'application/json' },
                        body: JSON.stringify({
                            screen: screen || (typeof padState !== 'undefined' && padState.page != null
                                ? 'pad_' + padState.page : 'pad_0'),
                            bindings: [token(), bindingBuilderToken('ext', reference.source, value, '', '__ext_missing_b__')]
                        }),
                        signal: request.signal
                    });
                    if (!response.ok) throw new Error('Source sample request failed (HTTP ' + response.status + ').');
                    const result = await response.json();
                    if (disposed || current !== generation) return;
                    if (!Array.isArray(result.resolved) || result.resolved.length !== 2 ||
                        result.resolved.some(entry => typeof entry?.value !== 'string')) {
                        throw new Error('Invalid source sample response.');
                    }
                    const first = result.resolved[0].value;
                    const second = result.resolved[1].value;
                    if (first === '__ext_missing_a__' && second === '__ext_missing_b__') {
                        acquisitionState = 'unavailable';
                    } else if (first !== second) {
                        throw new Error('The source value changed while reading. Choose Use value again.');
                    } else {
                        sample = first;
                        acquisitionState = 'received';
                    }
                }
                const truncated = sample !== undefined && new TextEncoder().encode(sample).length >= 127;
                const numeric = acquisitionState === 'received' && !truncated && bindingBuilderIsNumeric(sample);
                onUse({
                    providerId: 'external',
                    sourceId: reference.source + (value ? ';' + value : ''),
                    displayName: value ? reference.source + ': ' + value : reference.source,
                    reference: { ...reference, path: value },
                    acquisitionState, sample, sampleTruncated: truncated, cached: !value.startsWith('.@'),
                    formatModes: ['raw', 'number', 'text'],
                    limits: { tokenBytes: 191, labelBytes: 191, formatBytes: 23, pathBytes: 47, sampleBytes: 127 },
                    capabilities: { display: true, numericWidget: numeric, liveSampling: numeric }
                });
            } catch (error) {
                if (!disposed && current === generation) {
                    status.textContent = error.name === 'AbortError' ? 'Source sample request timed out. Try again.' : error.message;
                }
            } finally {
                clearTimeout(timeout);
                if (controller === request) controller = null;
                if (!disposed && current === generation) use.disabled = false;
            }
        };
        update();
        return () => {
            disposed = true;
            generation++;
            controller?.abort();
        };
    },
    buildBinding(candidate, selection) {
        if (new TextEncoder().encode(selection.format || '').length >= 24) {
            throw new Error('The format must be shorter than 24 UTF-8 bytes.');
        }
        const token = bindingBuilderToken('ext', candidate.reference.source, candidate.reference.path,
            selection.format || '', selection.fallback || '');
        const validation = validateBinding(token, { isWidgetBinding: selection.isWidgetBinding === true });
        if (!validation.valid) throw new Error(validation.errors[0].message);
        return token;
    },
    dispose() {}
};
BUTTON_BUILDER_PROVIDERS.push(externalDataBuilderProvider);

window.init_external_data_fragment = function () {
    const editor = document.getElementById('external-data-sources');
    const status = document.getElementById('external-data-status');
    const message = document.getElementById('external-data-message');
    const save = document.getElementById('external-data-save');
    const browser = document.getElementById('external-data-browser');
    const browserMessage = document.getElementById('external-data-browser-message');
    let browserSources = '';

    function renderBrowser(sources) {
        const names = JSON.stringify(sources.map(source => source.name));
        if (names === browserSources) return;
        browserSources = names;
        browser.replaceChildren();
        browserMessage.textContent = '';
        if (!sources.length) {
            browser.textContent = 'No sources configured.';
            return;
        }

        function row(parent, source, item, signal) {
            const container = item.type === 'object' || item.type === 'array';
            const line = document.createElement('div');
            line.className = 'external-data-node';
            const label = document.createElement('span');
            label.textContent = item.key + (item.key_truncated ? '…' : '');
            line.appendChild(label);
            if (container && item.path !== undefined) {
                const details = document.createElement('details');
                const summary = document.createElement('summary');
                const children = document.createElement('div');
                children.className = 'external-data-children';
                summary.textContent = label.textContent + ' (' + item.size + ' ' +
                    (item.type === 'array' ? 'items' : 'fields') + ')';
                details.append(summary, children);
                details.addEventListener('toggle', () => {
                    if (details.open && !children.childElementCount) load(children, source, item.path, 0, signal);
                });
                line.replaceChildren(details);
            } else if (container) {
                line.append(' (' + item.size + ' ' + (item.type === 'array' ? 'items' : 'fields') + ')');
            } else {
                line.classList.add('external-data-leaf');
                const value = document.createElement('code');
                value.textContent = item.type === 'string' ? JSON.stringify(item.value) : String(item.value ?? 'null');
                if (item.value_truncated) value.textContent += '…';
                line.appendChild(value);
            }
            if (!container && item.bindable && item.path !== undefined) {
                const binding = '[ext:' + source + (item.path ? ';' + item.path : '') + ']';
                const token = document.createElement('code');
                token.textContent = binding;
                const copy = document.createElement('button');
                copy.type = 'button';
                copy.className = 'btn btn-outline-secondary btn-sm external-data-copy';
                copy.setAttribute('aria-label', 'Copy binding for ' + item.key);
                copy.title = 'Copy binding';
                copy.innerHTML = '<svg width="16" height="16" viewBox="0 0 16 16" fill="none" ' +
                    'stroke="currentColor" stroke-width="1.5" aria-hidden="true" focusable="false">' +
                    '<rect x="5" y="5" width="9" height="9" rx="1"></rect>' +
                    '<path d="M11 5V3a1 1 0 0 0-1-1H3a1 1 0 0 0-1 1v7a1 1 0 0 0 1 1h2"></path></svg>';
                copy.addEventListener('click', async () => {
                    try {
                        await copyTextToClipboard(binding);
                        browserMessage.textContent = 'Binding copied.';
                    } catch (error) {
                        browserMessage.textContent = 'Could not copy binding: ' + error.message;
                    }
                });
                line.append(token, copy);
            } else if (!item.bindable) {
                const warning = document.createElement('small');
                warning.className = 'ms-2 text-muted';
                warning.textContent = item.type === 'null' ? 'Null values cannot be bound.' : 'This path cannot be bound or expanded.';
                line.appendChild(warning);
            }
            parent.appendChild(line);
        }

        async function load(parent, source, path, offset, signal) {
            const pending = document.createElement('p');
            pending.className = 'small';
            pending.textContent = 'Loading...';
            parent.appendChild(pending);
            try {
                while (true) {
                    const query = new URLSearchParams({ source, path, offset: String(offset) });
                    const response = await fetch('/api/external-data?' + query, { cache: 'no-store', signal });
                    if (!response.ok) {
                        const error = await response.json();
                        throw new Error(error.message || error.error || 'Inspection failed (HTTP ' + response.status + ').');
                    }
                    const data = await response.json();
                    if (signal.aborted || !parent.isConnected) return;
                    if (!data.available) {
                        throw new Error('No cached data available' + (data.error ? ': ' + data.error : '.'));
                    }
                    if (offset === 0 && path === '.') {
                        const state = document.createElement('p');
                        state.className = 'small';
                        state.textContent = 'Cached data: ' + data.state +
                            (data.age_seconds !== undefined ? ', last success ' + data.age_seconds + ' seconds ago' : '') +
                            (data.error ? ' — ' + data.error : '');
                        parent.insertBefore(state, pending);
                    }
                    if (Array.isArray(data.children)) {
                        data.children.forEach(item => row(parent, source, item, signal));
                    } else if (path === '.' && offset === 0) {
                        row(parent, source, { ...data, key: 'Value', path: '', bindable: data.type !== 'null' }, signal);
                    } else {
                        throw new Error('The cached data changed. Reopen the source to refresh.');
                    }
                    if (data.next_offset === undefined) break;
                    if (!Number.isSafeInteger(data.next_offset) || data.next_offset <= offset || data.next_offset > 16384) {
                        throw new Error('Invalid data page. Reopen the source to refresh.');
                    }
                    offset = data.next_offset;
                }
                pending.remove();
            } catch (error) {
                if (signal.aborted || !parent.isConnected) return;
                pending.textContent = 'Could not load data: ' + error.message + ' ';
                const retry = document.createElement('button');
                retry.type = 'button';
                retry.className = 'btn btn-outline-secondary btn-sm';
                retry.textContent = 'Retry';
                retry.addEventListener('click', () => {
                    pending.remove();
                    load(parent, source, path, offset, signal);
                });
                pending.appendChild(retry);
            }
        }

        sources.forEach(source => {
            const details = document.createElement('details');
            let controller;
            const summary = document.createElement('summary');
            const children = document.createElement('div');
            children.className = 'external-data-children';
            summary.textContent = 'Data source: ' + source.name;
            details.appendChild(summary);
            details.addEventListener('toggle', () => {
                controller?.abort();
                if (details.open) {
                    while (details.children.length > 1) details.lastChild.remove();
                    controller = new AbortController();
                    children.replaceChildren();
                    details.appendChild(children);
                    load(children, source.name, '.', 0, controller.signal);
                }
            });
            browser.appendChild(details);
        });
    }

    function render(sources) {
        status.replaceChildren();
        if (!sources.length) {
            status.textContent = 'No sources configured.';
            return;
        }
        sources.forEach(function (source) {
            const line = document.createElement('p');
            let text = source.name + ': ' + source.state;
            if (source.age_seconds !== undefined) text += ' (last success ' + source.age_seconds + ' seconds ago)';
            if (source.error) text += ' — ' + source.error;
            line.textContent = text;
            status.appendChild(line);
        });
    }

    async function refresh(updateEditor) {
        const response = await fetch('/api/config', { cache: 'no-store' });
        if (!response.ok) throw new Error('Unable to load source configuration.');
        const config = await response.json();
        if (!Array.isArray(config.external_data)) throw new Error('External data is unavailable.');
        render(config.external_data);
        renderBrowser(config.external_data);
        if (updateEditor) {
            editor.value = JSON.stringify(config.external_data.map(function (source) {
                return { name: source.name, url: source.url, refresh_seconds: source.refresh_seconds };
            }), null, 2);
        }
    }

    async function poll() {
        if (!status.isConnected) return;
        try {
            await refresh(false);
        } catch (error) {
            status.textContent = error.message;
        }
        if (status.isConnected) setTimeout(poll, 10000);
    }

    save.addEventListener('click', async function () {
        let sources;
        try {
            sources = JSON.parse(editor.value);
        } catch (error) {
            message.textContent = 'Enter a valid JSON array.';
            return;
        }
        if (!Array.isArray(sources)) {
            message.textContent = 'Enter a JSON array.';
            return;
        }
        save.disabled = true;
        try {
            const response = await fetch('/api/config?no_reboot=1', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ external_data: sources })
            });
            if (!response.ok) throw new Error('Save failed. Check source names, URLs, intervals, and device availability.');
            browserSources = '';
            await refresh(false).catch(function (error) {
                status.textContent = error.message;
            });
            message.textContent = '';
            showMessage('Sources saved.', 'success');
        } catch (error) {
            message.textContent = error.message;
        } finally {
            save.disabled = false;
        }
    });

    refresh(true).then(function () {
        setTimeout(poll, 10000);
    }).catch(function (error) {
        message.textContent = error.message;
    });
};

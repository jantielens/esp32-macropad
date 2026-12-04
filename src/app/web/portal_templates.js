(() => {
    const maxBytes = 32768;

    function status(message, kind) {
        const element = document.getElementById('templates-status');
        element.textContent = message;
        element.className = 'form-text mt-2' + (kind ? ' text-' + kind : '');
    }

    function errorMessage(payload) {
        const parts = [];
        if (payload && typeof payload.message === 'string') parts.push(payload.message);
        if (payload && typeof payload.code === 'string') parts.push('(' + payload.code + ')');
        if (payload && typeof payload.path === 'string') parts.push(payload.path);
        return (parts.join(' — ') || 'Template catalog request failed').slice(0, 320);
    }

    function inspectDraft(input) {
        const count = new TextEncoder().encode(input.value).length;
        document.getElementById('templates-byte-count').textContent = count + ' / ' + maxBytes + ' bytes';
        const syntax = document.getElementById('templates-syntax');
        const counts = document.getElementById('templates-node-count');
        const isObject = value => value !== null && typeof value === 'object' && !Array.isArray(value);
        let catalog;
        try {
            catalog = JSON.parse(input.value);
            syntax.textContent = isObject(catalog) && catalog.schema !== 2
                ? 'JSON syntax valid, but schema must be 2. Schema 1 is not migrated; firmware validates the catalog when saved.'
                : 'JSON syntax valid. Firmware validates the catalog when saved.';
        } catch (error) {
            syntax.textContent = 'Invalid JSON: ' + String(error.message).slice(0, 200);
            counts.textContent = 'Authored node counts unavailable.';
            return { count, valid: false };
        }
        const nodeCount = root => {
            const pending = [root];
            let total = 0;
            while (pending.length) {
                const node = pending.pop();
                if (!isObject(node) || typeof node.type !== 'string') return null;
                ++total;
                if ('children' in node) {
                    if (!Array.isArray(node.children)) return null;
                    for (const child of node.children) pending.push(child);
                }
                if ('item' in node) pending.push(node.item);
            }
            return total;
        };
        if (!isObject(catalog) || !Array.isArray(catalog.templates)) {
            counts.textContent = 'Authored node counts unavailable.';
        } else {
            const views = [];
            for (const template of catalog.templates) {
                if (!isObject(template)) {
                    views.push(null);
                    continue;
                }
                views.push({
                    id: typeof template.id === 'string' && template.id
                        ? template.id.slice(0, 32) : 'Template ' + (views.length + 1),
                    kind: 'base',
                    root: template.view
                });
                if (template.variants !== undefined && !Array.isArray(template.variants)) {
                    views.push(null);
                    continue;
                }
                for (const [index, variant] of (template.variants || []).entries()) {
                    views.push(isObject(variant) ? {
                        id: typeof template.id === 'string' && template.id
                            ? template.id.slice(0, 32) : 'Template ' + (views.length + 1),
                        kind: 'variant ' + (index + 1),
                        root: variant.view
                    } : null);
                }
            }
            const countsByView = views.map(view => view ? nodeCount(view.root) : null);
            if (countsByView.some(total => total === null)) {
                counts.textContent = 'Authored node counts unavailable.';
            } else {
                const details = countsByView.map((total, index) =>
                    views[index].id + ' ' + views[index].kind + ': ' + total + ' / 64');
                counts.textContent = 'Authored nodes across all views: ' +
                    countsByView.reduce((sum, total) => sum + total, 0) +
                    ' / 256 total; per-view: ' + details.join('; ') +
                    '. Draft feedback only; firmware validates the catalog when saved.';
            }
        }
        return { count, valid: true, catalog };
    }

    async function readSavedText() {
        const response = await fetch('/api/templates', { cache: 'no-store' });
        const text = await response.text();
        if (!response.ok) {
            let payload = {};
            try { payload = JSON.parse(text); } catch (_) {}
            throw new Error(errorMessage(payload));
        }
        return text;
    }

    async function initTemplatesFragment() {
        const input = document.getElementById('templates-json');
        const initialValue = input.value;
        let edited = false;
        input.addEventListener('input', () => {
            edited = true;
            inspectDraft(input);
            status('', '');
        });
        inspectDraft(input);

        try {
            const catalog = await window.padTemplateCatalogLoad(true);
            if (!edited && input.value === initialValue) input.value = JSON.stringify(catalog, null, 2);
            inspectDraft(input);
            if (!edited) status('Saved catalog loaded.', 'success');
        } catch (error) {
            status('Could not load the saved catalog. Your draft was kept. ' +
                String(error.message || error).slice(0, 240), 'danger');
        }

        document.getElementById('templates-save').addEventListener('click', async () => {
            const draft = inspectDraft(input);
            if (draft.count > maxBytes) {
                status('Catalog exceeds the 32768-byte limit.', 'danger');
                return;
            }
            if (!draft.valid) {
                status('Correct the JSON syntax before saving.', 'danger');
                return;
            }
            const body = input.value;
            status('Saving catalog…', '');
            try {
                const response = await fetch('/api/templates', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body
                });
                let result = {};
                try { result = await response.json(); } catch (_) {}
                if (!response.ok || result.success !== true) throw new Error(errorMessage(result));
                window.padTemplateCatalogSet(draft.catalog);
                if (result.warning && result.warning.message) {
                    const warning = String(result.warning.message).slice(0, 180);
                    status('Catalog saved. ' + warning, 'warning');
                    showMessage('Catalog saved. ' + warning, 'success');
                } else {
                    status('Catalog saved.', 'success');
                    showMessage('Catalog saved', 'success');
                }
            } catch (error) {
                status('Could not save catalog. ' + String(error.message || error).slice(0, 280), 'danger');
            }
        });

        document.getElementById('templates-download').addEventListener('click', async () => {
            try {
                const saved = await readSavedText();
                const blob = new Blob([saved], { type: 'application/json' });
                const url = URL.createObjectURL(blob);
                const link = document.createElement('a');
                link.href = url;
                link.download = 'templates.json';
                link.click();
                URL.revokeObjectURL(url);
                status('Saved catalog downloaded.', 'success');
            } catch (error) {
                status('Could not download saved catalog. ' +
                    String(error.message || error).slice(0, 280), 'danger');
            }
        });
    }

    window.init_templates_fragment = initTemplatesFragment;
})();

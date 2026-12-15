(() => {
    const root = typeof window === 'undefined' ? globalThis : window;
    let catalog = null;
    let catalogRequest = null;
    let unsubscribe = null;
    const listeners = new Set();
    const selectId = 'pad-edit-template-id';
    const statusId = 'pad-edit-template-status';

    function notify() {
        listeners.forEach(listener => listener(catalog));
    }

    function validCatalog(value) {
        return value && value.schema === 2 && Array.isArray(value.templates) &&
            value.templates.every(template => template && typeof template.id === 'string' &&
                typeof template.name === 'string');
    }

    function setCatalog(value) {
        if (!validCatalog(value)) throw new Error('Invalid template catalog response');
        catalog = value;
        notify();
    }

    function loadCatalog(force) {
        if (!force && catalog) return Promise.resolve(catalog);
        if (catalogRequest) return catalogRequest;
        catalogRequest = fetch('/api/templates', { cache: 'no-store' })
            .then(async response => {
                let value = {};
                try { value = await response.json(); } catch (_) {}
                if (!response.ok) {
                    throw new Error(String(value.message || 'Template catalog is unavailable').slice(0, 240));
                }
                if (!validCatalog(value)) throw new Error('Template catalog response is invalid');
                setCatalog(value);
                return catalog;
            })
            .finally(() => { catalogRequest = null; });
        return catalogRequest;
    }

    function subscribe(listener) {
        listeners.add(listener);
        if (catalog) listener(catalog);
        return () => listeners.delete(listener);
    }

    function syncSelector(preservedId) {
        const select = document.getElementById(selectId);
        if (!select) return;
        const selected = preservedId === undefined ? select.value : preservedId;
        select.replaceChildren();
        const placeholder = document.createElement('option');
        placeholder.value = '';
        placeholder.textContent = 'Select a template';
        select.appendChild(placeholder);
        if (catalog) {
            catalog.templates.forEach(template => {
                const option = document.createElement('option');
                option.value = template.id;
                option.textContent = template.name + ' (' + template.id + ')';
                select.appendChild(option);
            });
        }
        if (selected && !(catalog && catalog.templates.some(template => template.id === selected))) {
            const missing = document.createElement('option');
            missing.value = selected;
            missing.textContent = 'Missing: ' + selected;
            select.appendChild(missing);
        }
        select.value = selected || '';
    }

    function setSelectorStatus(message) {
        const status = document.getElementById(statusId);
        if (status) status.textContent = message;
    }

    root.padTemplateCatalogLoad = loadCatalog;
    root.padTemplateCatalogSet = setCatalog;

    padRegisterWidgetEditor({
        type: 'template',
        available: info => !!info?.widget_catalog?.some(widget => widget.type === 'template'),
        sections: [{ id: 'pad-edit-template-section', tab: 'Content' }],
        fields: [{ id: selectId, key: 'widget_template_id', kind: 'text', default: '' }],
        actions: {
            tap: true, longPress: true,
            bindings: () => [{ token: '[event:value]',
                description: 'Activated Template button value; available only when the button supplies a value.' }]
        },
        load(config) {
            const value = typeof config.widget_template_id === 'string' ? config.widget_template_id : '';
            syncSelector(value);
            setSelectorStatus(value && catalog &&
                !catalog.templates.some(template => template.id === value)
                ? 'This ID is not in the saved catalog.' : '');
        },
        init() {
            const select = document.getElementById(selectId);
            select.addEventListener('change', () => {
                const value = select.value;
                setSelectorStatus(value && catalog &&
                    !catalog.templates.some(template => template.id === value)
                    ? 'This ID is not in the saved catalog.' : '');
            });
            if (unsubscribe) unsubscribe();
            unsubscribe = subscribe(() => syncSelector());
            loadCatalog(false).then(() => {
                syncSelector();
                setSelectorStatus('');
            }).catch(error => {
                setSelectorStatus('Catalog unavailable. Existing selection was kept. ' +
                    String(error.message || error).slice(0, 180));
            });
        },
        dispose() {
            if (unsubscribe) unsubscribe();
            unsubscribe = null;
        }
    });
})();

const PAD_STATE_ICON_MAX_MAPPINGS = 16;

function padStateIconValues(input) {
    if (typeof input !== 'string' || new TextEncoder().encode(input).length > 191 || input.includes('\0'))
        throw new Error('Use at most 191 UTF-8 bytes of matching values.');
    const tokens = [];
    let pos = 0;
    const space = char => char !== undefined && /[ \t\r\n\v\f]/.test(char);
    do {
        while (space(input[pos])) pos++;
        let value = '';
        if (input[pos] === '"') {
            pos++;
            let closed = false;
            while (pos < input.length) {
                if (input[pos] === '"') {
                    if (input[pos + 1] === '"') { value += '"'; pos += 2; }
                    else { pos++; closed = true; break; }
                } else value += input[pos++];
            }
            if (!closed) throw new Error('Unclosed quote in matching values.');
            while (space(input[pos])) pos++;
            if (pos < input.length && input[pos] !== ',') throw new Error('Unexpected text after a quoted value.');
        } else {
            while (pos < input.length && input[pos] !== ',') {
                if (input[pos] === '"') throw new Error('Quote the entire value to escape a quote.');
                value += input[pos++];
            }
        }
        value = value.replace(/^[ \t\r\n\v\f]+|[ \t\r\n\v\f]+$/g, '');
        if (!value) throw new Error('Matching values must not contain empty tokens.');
        const numeric = /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/.test(value) && Number.isFinite(Number(value));
        tokens.push(numeric ? 'n:' + Number(value) : 's:' + value.replace(/[A-Z]/g, c => c.toLowerCase()));
        if (pos === input.length) break;
        pos++;
    } while (true);
    return tokens;
}

function padStateIconValidateMappings(rows) {
    if (!Array.isArray(rows) || rows.length < 1 || rows.length > PAD_STATE_ICON_MAX_MAPPINGS)
        throw new Error('Use 1 to 16 icon mappings.');
    const seen = new Set();
    rows.forEach((row, index) => {
        try {
            if (!row || Object.keys(row).some(key => key !== 'values' && key !== 'icon'))
                throw new Error('Mappings contain only matching values and an icon.');
            const tokens = padStateIconValues(row.values);
            if (!row.icon || typeof row.icon !== 'object' || !['mono', 'color'].includes(row.icon.kind))
                throw new Error('Choose an icon.');
            for (const token of tokens) {
                if (seen.has(token)) throw new Error('Matching values overlap within or across mappings.');
                seen.add(token);
            }
        } catch (error) {
            throw Object.assign(new Error('Mapping ' + (index + 1) + ': ' + error.message),
                { fieldIds: ['pad-edit-state-icon-values-' + index] });
        }
    });
}

(() => {
    const prefix = 'pad-edit-state-icon-';
    const input = name => document.getElementById(prefix + name);
    const readRows = () => JSON.parse(input('json').value || '[]');
    const writeRows = rows => { input('json').value = JSON.stringify(rows); };
    let expanded = new Set([0]);
    function syncColor() {
        const color = input('color');
        const foreground = padGetBindableColor('pad-edit-fg-color') || padGetEffectiveDefault('fg_color');
        color.dataset.colorFallback = padColorValue(foreground);
        padRefreshBindableColor(color);
        input('color-reset').style.display = color.value.trim() ? 'inline' : 'none';
    }
    function render() {
        const rows = readRows();
        const host = input('mappings');
        host.replaceChildren();
        rows.forEach((row, index) => {
            const group = document.createElement('details');
            group.className = 'editor-group state-icon-mapping';
            group.open = expanded.has(index);
            group.addEventListener('toggle', () => {
                if (!group.isConnected) return;
                if (group.open) expanded.add(index);
                else expanded.delete(index);
            });
            const summary = document.createElement('summary');
            const heading = document.createElement('span');
            heading.className = 'state-icon-mapping-heading';
            const title = document.createElement('span');
            title.textContent = 'Mapping ' + (index + 1);
            const values = document.createElement('span');
            values.className = 'state-icon-mapping-values';
            values.textContent = row.values || 'No values';
            values.title = row.values || 'No values';
            const preview = document.createElement('span');
            preview.className = 'state-icon-mapping-preview';
            if (row.icon) padAppendIconPreview(preview, row.icon);
            const body = document.createElement('div');
            body.className = 'editor-group-body';
            const valueGroup = document.createElement('div');
            valueGroup.className = 'form-group';
            const label = document.createElement('label');
            label.htmlFor = prefix + 'values-' + index;
            label.textContent = 'Matching value(s)';
            const text = document.createElement('input');
            text.type = 'text'; text.id = label.htmlFor; text.maxLength = 191; text.value = row.values || '';
            text.placeholder = 'e.g. 1, 2, 3 or off, idle';
            text.addEventListener('input', () => {
                row.values = text.value;
                values.textContent = values.title = row.values || 'No values';
                writeRows(rows); padWorkspaceEdit();
            });
            const iconGroup = document.createElement('div');
            iconGroup.className = 'form-group';
            const iconLabel = document.createElement('label');
            iconLabel.textContent = 'Icon';
            const choose = document.createElement('button');
            choose.type = 'button'; choose.className = 'btn btn-secondary';
            choose.textContent = 'Choose icon';
            choose.setAttribute('aria-label', 'Choose icon for mapping ' + (index + 1));
            const name = document.createElement('small');
            name.textContent = row.icon ? row.icon.catalog_id || 'Local image' : 'No icon selected';
            choose.addEventListener('click', () => padOpenIconPicker({
                currentIcon: row.icon,
                onSelect(icon) { row.icon = icon; writeRows(rows); render(); }
            }));
            const remove = document.createElement('button');
            remove.type = 'button'; remove.className = 'btn action-remove';
            remove.textContent = 'Remove';
            remove.setAttribute('aria-label', 'Remove mapping ' + (index + 1));
            remove.addEventListener('click', event => {
                event.preventDefault();
                event.stopPropagation();
                rows.splice(index, 1);
                expanded = new Set([...expanded].filter(slot => slot !== index)
                    .map(slot => slot > index ? slot - 1 : slot));
                writeRows(rows); render(); padWorkspaceEdit();
            });
            heading.append(title, values, preview, remove);
            summary.appendChild(heading);
            valueGroup.append(label, text);
            iconGroup.append(iconLabel, choose, name);
            body.append(valueGroup, iconGroup);
            group.append(summary, body);
            host.appendChild(group);
        });
        if (!rows.length) {
            const empty = document.createElement('small');
            empty.textContent = 'Add a mapping to associate values with an icon.';
            host.appendChild(empty);
        }
        input('add').disabled = rows.length >= PAD_STATE_ICON_MAX_MAPPINGS;
    }
    padRegisterWidgetEditor({
        type: 'state_icon',
        sections: [{ id: prefix + 'section', tab: 'Content' },
            { id: prefix + 'appearance-section', tab: 'Content' }],
        actions: { tap: true, longPress: true },
        fields: [
            { id: prefix + 'source', key: 'widget_data_binding', kind: 'text', default: '', binding: { isWidgetBinding: true } },
            { id: prefix + 'size', key: 'widget_state_icon_size_pct', kind: 'number', default: 0 },
            { id: prefix + 'color', key: 'widget_state_icon_color', kind: 'color', default: '', binding: {}, preview: syncColor }
        ],
        icons: {
            draft: () => readRows().map(row => row.icon).filter(Boolean),
            renderKey: (pad, button, slot) => padWidgetIconRenderKey(pad, button, slot,
                button.widget_state_icon_size_pct ?? 0, 0),
            size: (button, slot, width, height) => Math.max(1, Math.floor(
                Math.max(1, Math.min(width, height)) *
                (Number(button.widget_state_icon_size_pct) || 100) / 100))
        },
        init() {
            input('color').addEventListener('input', syncColor);
            document.getElementById('pad-edit-fg-color').addEventListener('input', syncColor);
            syncColor();
            input('add').addEventListener('click', () => {
                const rows = readRows();
                if (rows.length >= PAD_STATE_ICON_MAX_MAPPINGS) return;
                expanded.add(rows.length);
                rows.push({ values: '', icon: null }); writeRows(rows); render(); padWorkspaceEdit();
                input('values-' + (rows.length - 1)).focus();
            });
        },
        load(button) {
            expanded = new Set([0]);
            writeRows(button.widget_state_icon_mappings || [{ values: '', icon: null }]);
            render();
        },
        refresh: render,
        build(button) {
            const rows = readRows();
            padStateIconValidateMappings(rows);
            const size = Number(input('size').value || 0);
            if (!Number.isInteger(size) || size < 0 || size > 100)
                throw Object.assign(new Error('Icon size is out of range.'), { fieldIds: [prefix + 'size'] });
            for (const name of ['source', 'color']) {
                if (new TextEncoder().encode(input(name).value).length > 191 || input(name).value.includes('\0'))
                    throw Object.assign(new Error('Use at most 191 UTF-8 bytes.'), { fieldIds: [prefix + name] });
            }
            button.widget_state_icon_mappings = JSON.parse(JSON.stringify(rows));
        },
        dispose() { writeRows([]); }
    });
})();

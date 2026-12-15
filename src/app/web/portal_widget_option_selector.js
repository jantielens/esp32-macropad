(() => {
    const prefix = 'pad-edit-option-';
    const sources = () => deviceInfoCache?.list_sources || [];
    const id = (slot, name) => prefix + slot + '-' + name;
    const key = (slot, name) => 'widget_option_' + name + (slot === 1 ? '' : '_' + slot);
    const input = (slot, name) => document.getElementById(id(slot, name));
    const field = (slot, name, kind, binding) => ({
        id: id(slot, name), key: key(slot, name), kind, default: '', ...(binding ? { binding: {} } : {})
    });
    const fields = [
        { id: prefix + 'mode', key: 'widget_option_mode', kind: 'text', default: 'none', preview: syncMode },
        { id: prefix + 'source', key: 'widget_data_binding', kind: 'text', default: '', binding: { isWidgetBinding: true, collectionSource: true }, preview: syncMode },
        { id: prefix + 'selected', key: 'widget_data_binding_2', kind: 'text', default: '', binding: { isWidgetBinding: true } },
        { id: prefix + 'backgrounds', key: 'widget_option_backgrounds', kind: 'checkbox', default: false },
        { id: prefix + 'group-background', key: 'widget_option_group_background', kind: 'checkbox', default: false },
        { id: prefix + 'group-color', key: 'widget_option_group_color', kind: 'color', default: '', binding: {} },
        { id: prefix + 'background-color', key: 'widget_option_background_color', kind: 'color', default: '', binding: {} },
        { id: prefix + 'selected-fg', key: 'widget_option_selected_fg_color', kind: 'color', default: '' },
        { id: prefix + 'selected-bg', key: 'widget_option_selected_bg_color', kind: 'color', default: '' },
        { id: prefix + 'font-size', key: 'widget_option_font_size', kind: 'number', default: 0 },
        { id: prefix + 'icon-size', key: 'widget_option_icon_size_pct', kind: 'number', default: 0 },
        { id: prefix + 'padding', key: 'widget_option_icon_badge_padding', kind: 'number', default: 0 },
        { id: prefix + 'inset', key: 'widget_option_inset', kind: 'number', default: 4 },
        { id: prefix + 'height', key: 'widget_option_height_pct', kind: 'number', default: 100 },
    ];
    for (let slot = 1; slot <= 5; slot++) {
        fields.push(field(slot, 'label', 'label', true), field(slot, 'value', 'text', false),
            field(slot, 'fg_color', 'color', true), field(slot, 'bg_color', 'color', true),
            field(slot, 'state', 'text', true), field(slot, 'weight', 'number', false));
    }

    function readIcon(slot) {
        const value = input(slot, 'icon').value;
        return value ? JSON.parse(value) : null;
    }
    function setIcon(slot, icon) {
        input(slot, 'icon').value = icon ? JSON.stringify(icon) : '';
        input(slot, 'icon-name').textContent = icon ? (icon.catalog_id || 'Local image') : 'Choose icon';
        input(slot, 'icon-remove').disabled = !icon;
    }
    function fail(slot, name, message) {
        throw Object.assign(new Error('Option ' + slot + ': ' + message), { fieldIds: [id(slot, name)] });
    }
    function syncMode() {
        const collection = sources().some(source => source.token === document.getElementById(prefix + 'source').value.trim());
        const bound = document.getElementById(prefix + 'mode').value === 'bound';
        document.getElementById(prefix + 'source-group').hidden =
            collection || (!bound && !document.getElementById(prefix + 'source').value.trim());
        document.getElementById(prefix + 'selected-group').hidden = !collection || !bound;
        const select = document.getElementById(prefix + 'collection');
        select.value = collection ? document.getElementById(prefix + 'source').value.trim() : '';
        padRefreshActionBindingHints();
    }
    function syncColors() {
        const track = PAD_FIRMWARE_DEFAULTS.widget_track_color || '';
        const background = padGetBindableColor(prefix + 'background-color') || track;
        const foreground = padGetBindableColor('pad-edit-fg-color') || padGetEffectiveDefault('fg_color');
        fields.filter(field => field.kind === 'color').forEach(field => {
            const colorInput = document.getElementById(field.id);
            let fallback = track;
            if (field.key === 'widget_option_selected_fg_color') fallback = PAD_FIRMWARE_DEFAULTS.widget_option_selected_fg_color;
            else if (field.key === 'widget_option_selected_bg_color') fallback = PAD_FIRMWARE_DEFAULTS.widget_option_selected_bg_color;
            else if (/^widget_option_fg_color(?:_\d+)?$/.test(field.key)) fallback = foreground;
            else if (/^widget_option_bg_color(?:_\d+)?$/.test(field.key)) fallback = background;
            colorInput.dataset.colorFallback = padColorValue(fallback);
            padRefreshBindableColor(colorInput);
            document.getElementById(field.id + '-reset').style.display = colorInput.value.trim() ? 'inline' : 'none';
        });
    }
    padRegisterWidgetEditor({
        type: 'option_selector',
        available: info => !!(info && info.has_display === true),
        sections: [{ id: 'pad-edit-option-selector-section', tab: 'Content' },
            { id: 'pad-edit-option-slots-section', tab: 'Content' },
            { id: 'pad-edit-option-colors-section', tab: 'Content' },
            { id: 'pad-edit-option-layout-section', tab: 'Content' },
            { id: 'pad-edit-option-action-note', tab: 'Actions' }],
        fields,
        icons: {
            draft: () => Array.from({ length: 5 }, (_, index) => readIcon(index + 1)).filter(Boolean),
            renderKey: padOptionIconRenderKey,
            size(button, slot, width, height) {
                const weights = padOptionWeights(button);
                width = Math.ceil(width * weights[slot - 1] / weights.reduce((sum, weight) => sum + weight, 0));
                height = Math.max(1, Math.floor(height * Number(button.widget_option_height_pct ?? 100) / 100));
                const inset = Number(button.widget_option_inset ?? 4);
                width -= 2 * Math.min(inset, Math.floor(Math.max(0, width - 1) / 2));
                height -= 2 * Math.min(inset, Math.floor(Math.max(0, height - 1) / 2));
                const usable = Math.max(1, Math.min(width, height) - (Number(button.widget_option_icon_badge_padding) || 0) * 2);
                return Math.max(1, Math.floor(usable * (Number(button.widget_option_icon_size_pct) || 100) / 100));
            }
        },
        disclosureSettings: Array.from({ length: 5 }, (_, index) => ({
            group: id(index + 1, 'section'), key: key(index + 1, 'icon')
        })),
        actions: {
            tap: true, longPress: false,
            bindings: gesture => gesture === 'tap' ? [
                { token: '[event:value]', description: 'Selected option value, not its label; requires a configured value or List source.' },
                ...padWidgetItemActionBindings(document.getElementById(prefix + 'source').value.trim())
            ] : [],
            labels: () => ['Option action', 'Long-press action'],
            buildTap: () => actionEditorListBuild(padActionPrefixes('tap'))
        },
        init() {
            const container = document.getElementById('pad-edit-option-slots');
            container.innerHTML = Array.from({ length: 5 }, (_, index) => {
                const slot = index + 1;
                const text = (name, label, binding = false, help = '') => '<div class="form-group"><label for="' + id(slot, name) + '">' + label +
                    (binding ? ' <span class="fx-hint" onclick="showBindingHelp()">fx</span>' : '') + '</label>' +
                    '<input type="text" id="' + id(slot, name) + '" maxlength="' + (name === 'value' ? 63 : 191) + '"' +
                    (help ? ' aria-describedby="' + id(slot, name) + '-help"' : '') + '>' +
                    (help ? '<small id="' + id(slot, name) + '-help">' + help + '</small>' : '') + '</div>';
                const color = (name, label) => '<div class="form-group"><label for="' + id(slot, name) + '">' + label +
                    ' <span class="fx-hint" onclick="showBindingHelp()">fx</span></label><div class="bindable-color"><div class="bc-swatch"></div>' +
                    '<input type="text" class="bc-input" id="' + id(slot, name) + '" maxlength="191" placeholder="Auto"></div></div>';
                return '<details class="editor-group" id="' + id(slot, 'section') + '"><summary>Option ' + slot + '</summary>' +
                    '<div class="editor-group-body">' + text('label', 'Label', true) +
                    '<div class="form-group"><button type="button" class="btn btn-secondary" id="' + id(slot, 'choose') +
                    '"><span id="' + id(slot, 'icon-name') + '">Choose icon</span></button> ' +
                    '<button type="button" class="btn btn-outline-secondary" id="' + id(slot, 'icon-remove') + '">Remove icon</button>' +
                    '<input type="hidden" id="' + id(slot, 'icon') + '"><small>Choose a label or an icon.</small></div>' +
                    text('value', 'Value', false, 'Use [event:value] in a dynamic action argument to insert this value. Required in Bound mode; otherwise optional. If set, use 1–63 ASCII letters, digits, _ or -. Nonempty values must be distinct in Local and Bound modes.') +
                    '<details class="style-overrides" id="' + id(slot, 'overrides') + '"><summary>Style overrides (optional)</summary>' +
                    text('state', 'State', true, 'Optional: enabled, disabled, hidden, or a binding.') +
                    '<div class="widget-row option-selector-row">' + color('fg_color', 'Foreground') +
                    color('bg_color', 'Background') + '</div>' +
                    '<div class="form-group"><label for="' + id(slot, 'weight') + '">Weight</label>' +
                    '<input type="number" id="' + id(slot, 'weight') + '" min="1" max="1000" step="1" placeholder="Auto" aria-describedby="' + id(slot, 'weight') + '-help">' +
                    '<small id="' + id(slot, 'weight') + '-help">Relative width, 1-1000. Blank defaults to 1 for labels and icons. Set a weight on an empty option to reserve space; clear it to remove the spacer.</small></div>' +
                    '</details>' +
                    '</div></details>';
            }).join('');
            document.getElementById(prefix + 'mode').addEventListener('change', syncMode);
            document.getElementById(prefix + 'source').addEventListener('change', syncMode);
            const select = document.getElementById(prefix + 'collection');
            select.replaceChildren();
            const staticOption = document.createElement('option');
            staticOption.value = '';
            staticOption.textContent = 'Static options';
            select.appendChild(staticOption);
            sources().forEach(source => {
                const option = document.createElement('option');
                option.value = source.token;
                option.textContent = source.title;
                select.appendChild(option);
            });
            document.getElementById(prefix + 'collection-group').hidden = !sources().length;
            select.addEventListener('change', () => {
                document.getElementById(prefix + 'source').value = select.value;
                syncMode();
                padWorkspaceEdit();
            });
            syncMode();
            for (let slot = 1; slot <= 5; slot++) {
                input(slot, 'choose').addEventListener('click', () => padOpenIconPicker({
                    currentIcon: readIcon(slot),
                    onSelect(icon) {
                        setIcon(slot, icon);
                        input(slot, 'label').value = '';
                    }
                }));
                input(slot, 'icon-remove').addEventListener('click', () => {
                    setIcon(slot, null);
                    padWorkspaceEdit();
                });
                input(slot, 'label').addEventListener('input', () => {
                    if (input(slot, 'label').value) setIcon(slot, null);
                });
            }
            fields.filter(field => field.kind === 'color').forEach(field => {
                const colorInput = document.getElementById(field.id);
                const container = colorInput.closest('.bindable-color');
                if (container.dataset.optionAutoInit) return;
                container.dataset.optionAutoInit = '1';
                const reset = document.createElement('button');
                reset.type = 'button';
                reset.id = field.id + '-reset';
                reset.className = 'reset-hint material-symbols-outlined option-color-reset';
                reset.title = 'Reset to default';
                const label = document.querySelector('label[for="' + field.id + '"]');
                const slot = field.id.match(/^pad-edit-option-(\d+)-/);
                const name = (slot ? 'Option ' + slot[1] + ' ' : '') +
                    label.textContent.replace(/\s*fx\s*$/, '').trim();
                reset.setAttribute('aria-label', 'Use automatic color for ' + name);
                reset.textContent = 'restart_alt';
                reset.addEventListener('click', () => padSetBindableColor(field.id, ''));
                label.appendChild(reset);
                colorInput.addEventListener('input', syncColors);
            });
            const foreground = document.getElementById('pad-edit-fg-color');
            if (!foreground.dataset.optionColorsInit) {
                foreground.dataset.optionColorsInit = '1';
                foreground.addEventListener('input', syncColors);
            }
            syncColors();
        },
        load(button) {
            for (let slot = 1; slot <= 5; slot++) setIcon(slot, button[key(slot, 'icon')] || null);
            syncMode();
        },
        build(button) {
            const mode = button.widget_option_mode;
            const seen = new Set();
            if (!Number.isInteger(button.widget_option_height_pct) ||
                button.widget_option_height_pct < 1 || button.widget_option_height_pct > 100)
                throw Object.assign(new Error('Selector height must be an integer from 1 to 100.'), { fieldIds: [prefix + 'height'] });
            for (const name of ['source', 'selected', 'group-color', 'background-color']) {
                if (new TextEncoder().encode(document.getElementById(prefix + name).value).length > 191)
                    throw Object.assign(new Error('Use at most 191 UTF-8 bytes.'), { fieldIds: [prefix + name] });
            }
            for (const name of ['selected-fg', 'selected-bg']) {
                const value = document.getElementById(prefix + name).value.trim();
                if (value && !/^#[0-9a-f]{6}$/i.test(value))
                    throw Object.assign(new Error('Choose a #RRGGBB color.'), { fieldIds: [prefix + name] });
            }
            for (let slot = 1; slot <= 5; slot++) {
                const icon = readIcon(slot);
                const label = button[key(slot, 'label')] || '';
                const value = button[key(slot, 'value')] || '';
                const weight = button[key(slot, 'weight')];
                if (sources().some(source => source.token === button.widget_data_binding) && (label || icon || value))
                    fail(slot, 'label', 'Remove static options when using a List source.');
                if (weight !== undefined && (!Number.isInteger(weight) || weight < 1 || weight > 1000))
                    fail(slot, 'weight', 'Weight must be an integer from 1 to 1000.');
                if (icon) button[key(slot, 'icon')] = icon;
                if (value && (!(label || icon) || !/^[A-Za-z0-9_-]{1,63}$/.test(value)))
                    fail(slot, 'value', 'A value requires a label or icon and must use 1–63 ASCII letters, digits, _ or -.');
                if ((label || icon) && !value && mode === 'bound')
                    fail(slot, 'value', 'A value is required in Bound mode.');
                if (label && icon) fail(slot, 'label', 'Choose either a label or an icon.');
                const normalized = value.toLowerCase();
                if (value && mode !== 'none' && seen.has(normalized)) fail(slot, 'value', 'Values must be distinct.');
                if (value) seen.add(normalized);
                for (const name of ['label', 'fg_color', 'bg_color', 'state']) {
                    if (new TextEncoder().encode(button[key(slot, name)] || '').length > 191)
                        fail(slot, name, 'Use at most 191 UTF-8 bytes.');
                }
            }
        }
    });
})();

function padOptionWeights(button) {
    return Array.from({ length: 5 }, (_, index) => {
        const suffix = index ? '_' + (index + 1) : '';
        const hasContent = button['widget_option_label' + suffix] || button['widget_option_icon' + suffix];
        return Number(button['widget_option_weight' + suffix] ?? (hasContent ? 1 : 0));
    });
}

function padOptionIconRenderKey(payload, button, slot) {
    const extra = padOptionWeights(button);
    if (Number(button.widget_option_inset ?? 4) !== 4) extra.push('inset', button.widget_option_inset);
    if (Number(button.widget_option_height_pct ?? 100) !== 100) extra.push('height', button.widget_option_height_pct);
    return padWidgetIconRenderKey(payload, button, slot,
        button.widget_option_icon_size_pct ?? 0, button.widget_option_icon_badge_padding ?? 0, extra);
}

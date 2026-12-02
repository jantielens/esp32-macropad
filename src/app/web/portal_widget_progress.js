(() => {
    const prefix = 'pad-edit-progress-';
    const input = name => document.getElementById(prefix + name);
    const fail = (name, message) => {
        throw Object.assign(new Error(message), { fieldIds: [prefix + name] });
    };
    const field = (name, key, kind, value, binding) =>
        ({ id: prefix + name, key, kind, default: value, binding });
    let preserveExactCount = false;
    const fields = [
        field('max', 'widget_progress_max', 'text', '100', { isWidgetBinding: true }),
        field('units', 'widget_progress_units', 'text', 'auto', { isWidgetBinding: true }),
        field('auto-fit', 'widget_progress_auto_fit', 'checkbox', true),
        field('min', 'widget_progress_min', 'text', '0', { isWidgetBinding: true }),
        field('invert', 'widget_progress_invert', 'checkbox', false),
        field('layout', 'widget_progress_layout', 'text', 'grid'),
        field('columns', 'widget_progress_columns', 'text', 'auto'),
        field('shape', 'widget_progress_shape', 'text', 'circle'),
        field('aspect', 'widget_progress_aspect', 'number', 1),
        field('thickness', 'widget_progress_thickness', 'text', 'auto'),
        field('gap-x', 'widget_progress_gap_x', 'text', 'auto'),
        field('gap-y', 'widget_progress_gap_y', 'text', 'auto'),
        field('rounding', 'widget_progress_rounding', 'number', 0),
        field('inactive-style', 'widget_progress_inactive_style', 'text', 'auto'),
        field('inactive-color', 'widget_progress_inactive_color', 'color', 'auto', {}),
        field('inactive-size', 'widget_progress_inactive_size', 'number', 25),
        field('inactive-outline-width', 'widget_progress_inactive_outline_width', 'number', 2),
        field('partial', 'widget_progress_partial', 'text', 'size'),
        field('order', 'widget_progress_order', 'text', 'rows'),
        field('origin', 'widget_progress_origin', 'text', 'top_left'),
        field('seed', 'widget_progress_seed', 'number', 84721),
        field('direction', 'widget_progress_fill_direction', 'text', 'auto'),
        field('effect', 'widget_progress_effect', 'text', 'grow'),
        field('duration', 'widget_anim_ms', 'number', 300),
        field('stagger', 'widget_progress_stagger_ms', 'number', 0)
    ];
    for (let reference = 1; reference <= 3; reference++) {
        fields.push(
            field('ref-' + reference + '-value', 'widget_progress_ref_' + reference + '_value', 'text', '', { isWidgetBinding: true }),
            field('ref-' + reference + '-color', 'widget_progress_ref_' + reference + '_color', 'color',
                () => PAD_FIRMWARE_DEFAULTS.widget_reference_color, {}),
            field('ref-' + reference + '-pattern', 'widget_progress_ref_' + reference + '_pattern', 'number', 0)
        );
    }
    const seriesFields = [];
    const seriesName = (name, source) => name + (source === 1 ? '' : '-' + source);
    const iconKey = source => 'widget_progress_icon' + (source === 1 ? '' : '_' + source);
    const readIcon = source => JSON.parse(input(seriesName('icon', source)).value || 'null');
    function setIcon(source, icon) {
        input(seriesName('icon', source)).value = icon ? JSON.stringify(icon) : '';
        input(seriesName('icon-name', source)).textContent = icon ? icon.catalog_id : 'Use shared Circle/Block shape';
        input(seriesName('icon-remove', source)).disabled = !icon;
    }
    for (let source = 1; source <= 4; source++) {
        const suffix = source === 1 ? '' : '_' + source;
        const value = field(seriesName('current', source), 'widget_data_binding' + suffix, 'text', '', { isWidgetBinding: true });
        const color = field(seriesName('active-color', source), 'widget_progress_active_color' + suffix, 'color',
            source === 1 ? 'auto' : () => PAD_FIRMWARE_DEFAULTS['widget_series_color' + suffix], {});
        seriesFields.push(value, color);
    }
    fields.unshift(...seriesFields);
    const base = {
        layout: 'grid', columns: 'auto', shape: 'circle', aspect: 1, thickness: 'auto',
        'gap-x': 'auto', 'gap-y': 'auto', rounding: 0, 'active-color': 'auto',
        'inactive-style': 'auto', 'inactive-color': 'auto', 'inactive-size': 25, 'inactive-outline-width': 2,
        partial: 'size', order: 'rows', origin: 'top_left', seed: 84721,
        direction: 'auto', effect: 'grow', duration: 300, stagger: 0
    };
    const recipes = {
        growing_dots: { columns: 5, 'gap-x': 6, 'gap-y': 6 },
        uniform_dots: { columns: 6, 'gap-x': 8, 'gap-y': 8, 'inactive-size': 100, partial: 'fill' },
        dense_dots: { columns: 12, 'gap-x': 5, 'gap-y': 5, 'inactive-size': 100, partial: 'fill', origin: 'bottom_left', direction: 'up' },
        soft_waffle: { columns: 10, shape: 'block', 'gap-x': 2, 'gap-y': 2, rounding: 20, 'inactive-size': 100, partial: 'fill', origin: 'bottom_left', direction: 'up' },
        pixel_blocks: { columns: 12, shape: 'block', 'gap-x': 2, 'gap-y': 2, 'inactive-size': 100, partial: 'fill' },
        capsule_matrix: { columns: 6, shape: 'block', aspect: 22 / 12, 'gap-x': 5, 'gap-y': 7, rounding: 50, 'inactive-size': 100, partial: 'fill', origin: 'bottom_left', direction: 'up' },
        rounded_strip: { layout: 'horizontal', shape: 'block', thickness: 19, 'gap-x': 4, 'gap-y': 4, rounding: 50, 'inactive-size': 100, partial: 'fill' },
        fine_strip: { layout: 'horizontal', shape: 'block', thickness: 14, 'gap-x': 3, 'gap-y': 3, 'inactive-size': 100, partial: 'fill' },
        vertical_stack: { layout: 'vertical', shape: 'block', thickness: 34, 'gap-x': 6, 'gap-y': 4, rounding: 50, 'inactive-size': 100, partial: 'fill', origin: 'bottom_left', direction: 'up' }
    };
    function syncColors() {
        const foreground = padGetBindableColor('pad-edit-fg-color') || padGetEffectiveDefault('fg_color');
        const fallback = padColorNormalizeLiteral(foreground) || padColorValue(foreground);
        for (const f of fields.filter(f => f.kind === 'color')) {
            const name = f.id.slice(prefix.length);
            const el = input(name);
            const defaultValue = typeof f.default === 'function' ? f.default() : f.default;
            el.dataset.colorFallback = defaultValue === 'auto' ? fallback : defaultValue;
            padRefreshBindableColor(el);
            const swatch = el.closest('.bindable-color').querySelector('.bc-swatch');
            swatch.title = el.value.trim() ? '' : (name.startsWith('active-color') || name.startsWith('ref-')
                ? 'Automatic: button foreground'
                : 'Automatic: muted foreground or panel ink');
            if (name.startsWith('active-color')) {
                const source = name === 'active-color' ? 1 : Number(name.split('-').pop());
                padWidgetSetGroupColor(prefix + 'source-' + source,
                    { ...f, default: el.dataset.colorFallback }, el.dataset.bindingResolved);
            }
        }
    }
    function syncResets() {
        fields.filter(f => f.id !== prefix + 'seed').forEach(f => {
            const el = document.getElementById(f.id);
            const reset = document.getElementById(f.id + '-reset');
            if (!reset) return;
            const value = f.kind === 'checkbox' ? el.checked : el.value.trim();
            const fallback = typeof f.default === 'function' ? f.default() : f.default;
            const isDefault = f.kind === 'color'
                ? !value || String(value).toLowerCase() === String(fallback).toLowerCase()
                : String(value) === String(fallback);
            reset.style.display = isDefault || el.disabled ? 'none' : 'inline';
        });
    }
    function sync() {
        const automatic = input('units').value.trim().toLowerCase() === 'auto';
        input('auto-fit').disabled = automatic;
        if (automatic) input('auto-fit').checked = true;
        input('units-help').textContent = automatic
            ? 'Auto chooses density from the available pixels and always fits a complete grid.'
            : input('auto-fit').checked
            ? 'Approximate units: fits a nearby complete grid. Use Auto columns for the best fit.'
            : 'Exact visual units, independent of the range: 1–1024, if space and memory permit.';
        const grid = input('layout').value === 'grid';
        const block = input('shape').value === 'block';
        input('columns-wrap').hidden = !grid;
        input('aspect-wrap').hidden = !grid || !block;
        input('thickness-wrap').hidden = grid || !block;
        input('rounding-wrap').hidden = !block;
        input('gap-y-wrap').hidden = input('gaps-linked').checked;
        input('inactive-options').hidden = input('inactive-style').value === 'hidden';
        input('inactive-outline-width-wrap').hidden = !['auto', 'outline'].includes(input('inactive-style').value);
        input('reshuffle-wrap').hidden = input('order').value !== 'random';
        const range = ['min', 'max'].map(name => {
            const value = input(name).value.trim();
            return value && Number.isFinite(Number(value)) ? Number(value) : null;
        });
        const ordinary = (range[0] !== null && range[0] >= 0) || (range[1] !== null && range[1] <= 0);
        const diverging = ordinary ? false : range.includes(null) ? null : true;
        const references = [1, 2, 3].some(reference => input('ref-' + reference + '-value').value.trim());
        input('scale-help').hidden = diverging === false;
        input('scale-help').textContent = diverging === null
            ? 'The resolved range determines the behavior: minimum below 0 and maximum above 0 stack each sign independently around zero. Crossing-zero ranges require Rows or Columns order and no inversion.'
            : 'Positive and negative values stack independently around zero. Use Rows or Columns order and turn inversion off.';
        input('order-help').hidden = diverging === false && !references;
        input('min-help').textContent = diverging
            ? 'Negative capacity. Must be below zero; zero position follows the range.'
            : 'The value at which no units are active, before inversion.';
        input('max-help').textContent = diverging
            ? 'Positive capacity. Must be above zero; each sign clips independently.'
            : 'The value at which all units are active, before inversion.';
        input('sources-help').textContent = diverging
            ? 'Positive and negative values stack independently away from zero, in series order. They are never netted together.'
            : diverging === null
            ? 'A resolved range crossing zero allows signed contributions. Otherwise, additional sources require minimum 0 and nonnegative values. Stacking requires inversion off.'
            : 'Additional sources stack in series order. Values must be nonnegative, minimum must be 0, and inversion must be off. Size and Fill share units at fractional boundaries; Whole rounds combined coverage to the nearest full unit (50% rounds up) and uses its largest contributor.';
        for (const option of input('order').options || [])
            option.disabled = (diverging || references) && !['rows', 'columns'].includes(option.value);
        syncResets();
    }
    function setValues(values) {
        Object.entries(values).forEach(([name, value]) => {
            input(name).value = name.endsWith('-color') && value === 'auto' ? '' : String(value);
        });
        if ('gap-x' in values || 'gap-y' in values)
            input('gaps-linked').checked = input('gap-x').value === input('gap-y').value;
        syncColors();
        sync();
        input('stagger').dispatchEvent(new Event('input', { bubbles: true }));
    }
    fields.filter(f => f.kind === 'color').forEach(f => {
        f.preview = resolved => {
            const el = document.getElementById(f.id);
            el.dataset.bindingResolved = resolved || '';
            if (el.value.trim().toLowerCase() === 'auto') el.value = '';
            syncColors();
        };
    });
    for (const name of ['min', 'max'])
        fields.find(f => f.id === prefix + name).preview = sync;
    fields[fields.length - 1].preview = () => {
        if (preserveExactCount) {
            input('auto-fit').checked = false;
            preserveExactCount = false;
        }
        sync();
    };
    function numberOrBinding(name, allowBlank) {
        const value = input(name).value.trim();
        if (!value && allowBlank) return null;
        if (new TextEncoder().encode(value).length > (name.startsWith('current') ? 191 : 63))
            fail(name, 'Value is too long');
        if (value.includes('[')) return null;
        if (!/^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/.test(value) ||
            !Number.isFinite(Number(value))) fail(name, 'Enter a finite number or binding');
        return Number(value);
    }
    function autoInteger(button, name, key, minimum, maximum) {
        const value = input(name).value.trim().toLowerCase();
        if (!value || value === 'auto') { button[key] = 'auto'; return; }
        if (!/^\d+$/.test(value) || Number(value) < minimum || Number(value) > maximum)
            fail(name, 'Enter Auto or a whole number from ' + minimum + ' to ' + maximum);
        button[key] = Number(value);
    }
    function build(button) {
        delete button.widget_progress_diverging;
        button.widget_progress_match_spacing = input('gaps-linked').checked;
        const stacked = [2, 3, 4].some(source => input(seriesName('current', source)).value.trim());
        const min = numberOrBinding('min', false);
        const max = numberOrBinding('max', false);
        const automatic = input('units').value.trim().toLowerCase() === 'auto';
        const units = automatic ? null : numberOrBinding('units', false);
        button.widget_progress_auto_fit = automatic || input('auto-fit').checked;
        if (automatic) button.widget_progress_units = 'auto';
        if (min !== null && max !== null && max <= min) fail('max', 'Maximum must exceed minimum');
        const diverging = min !== null && max !== null && min < 0 && max > 0;
        const ordinary = (min !== null && min >= 0) || (max !== null && max <= 0);
        for (let source = 1; source <= 4; source++) {
            const icon = readIcon(source);
            if (icon) {
                if (icon.kind !== 'mono' || !/^material-symbols:[a-z0-9][a-z0-9-]*$/.test(icon.catalog_id || ''))
                    fail(seriesName('icon-choose', source), 'Choose a Material icon');
                button[iconKey(source)] = icon;
            } else delete button[iconKey(source)];
            const name = seriesName('current', source);
            const value = numberOrBinding(name, true);
            if (ordinary && stacked && value !== null && value < 0) fail(name, 'Stacked Progress requires nonnegative series');
        }
        if (diverging) {
            if (input('invert').checked) fail('invert', 'Diverging Progress cannot be inverted');
        } else {
            if (ordinary && stacked && min !== null && min !== 0) fail('min', 'Stacked Progress requires minimum zero');
            if (stacked && input('invert').checked) fail('invert', 'Stacked Progress cannot be inverted');
        }
        let references = false;
        for (let reference = 1; reference <= 3; reference++) {
            const name = 'ref-' + reference;
            numberOrBinding(name + '-value', true);
            references ||= !!input(name + '-value').value.trim();
            const pattern = Number(input(name + '-pattern').value);
            if (!Number.isInteger(pattern) || pattern < 0 || pattern > 2)
                fail(name + '-pattern', 'Choose Solid, Dotted, or Dashed');
        }
        if ((diverging || references) && !['rows', 'columns'].includes(input('order').value))
            fail('order', 'Diverging Progress and reference boundaries require Rows or Columns order');
        if (units !== null && (!Number.isInteger(units) || units < 1 || units > 1024))
            fail('units', 'Unit count must be a whole number from 1 to 1024');
        for (const [name, key, minValue, maxValue] of [
            ['columns', 'widget_progress_columns', 1, 1024],
            ['thickness', 'widget_progress_thickness', 1, 100],
            ['gap-x', 'widget_progress_gap_x', 0, 256],
            ['gap-y', 'widget_progress_gap_y', 0, 256]
        ]) autoInteger(button, name, key, minValue, maxValue);
        if (button.widget_progress_auto_fit && diverging && input('layout').value === 'grid' &&
            input('order').value === 'columns' && Number.isInteger(button.widget_progress_columns) &&
            button.widget_progress_columns % 2)
            fail('columns', 'Auto-fit across zero requires Auto or even columns');
        for (const f of fields.filter(f => f.kind === 'color')) {
            const name = f.id.slice(prefix.length);
            const value = input(name).value.trim();
            if (new TextEncoder().encode(value).length > (name.startsWith('ref-') ? 63 : 191) ||
                (value && value !== 'auto' && !/^#[0-9a-f]{6}$/i.test(value) && !value.includes('[')))
                fail(name, 'Enter Auto, a #RRGGBB color, or a binding');
        }
        for (const [name, minimum, maximum, integer] of [
            ['aspect', 0.1, 10, false], ['rounding', 0, 50, true],
            ['inactive-size', 1, 100, true], ['inactive-outline-width', 1, 10, true], ['duration', 0, 5000, true],
            ['stagger', 0, 1000, true], ['seed', 0, 4294967295, true]
        ]) {
            const value = Number(input(name).value);
            if (!Number.isFinite(value) || value < minimum || value > maximum ||
                (integer && !Number.isInteger(value))) fail(name, 'Value is outside the supported range');
        }
    }
    padRegisterWidgetEditor({
        type: 'progress',
        sections: [{ id: prefix + 'section', tab: 'Content' }],
        fields,
        actions: { tap: true, longPress: true },
        icons: {
            draft: () => [1, 2, 3, 4].map(readIcon).filter(Boolean),
            // Use the widget's available square as a safe upper bound for bound unit counts.
            renderKey: (pad, button, slot) => padWidgetIconRenderKey(pad, button, slot, 0, 0)
        },
        load(button) {
            for (let source = 1; source <= 4; source++) setIcon(source, button[iconKey(source)]);
            const units = button.widget_progress_units;
            preserveExactCount = button.widget_progress_auto_fit === undefined &&
                units !== undefined && String(units).trim().toLowerCase() !== 'auto';
            const x = button.widget_progress_gap_x ?? 'auto';
            const y = button.widget_progress_gap_y ?? 'auto';
            input('gaps-linked').checked = button.widget_progress_match_spacing === true &&
                String(x) === String(y);
            input('preset').value = '';
        },
        init() {
            for (let source = 1; source <= 4; source++) {
                input(seriesName('icon-choose', source)).addEventListener('click', () => padOpenIconPicker({
                    monoOnly: true,
                    currentIcon: readIcon(source),
                    onSelect: icon => setIcon(source, icon)
                }));
                input(seriesName('icon-remove', source)).addEventListener('click', () => {
                    setIcon(source, null);
                    padWorkspaceEdit();
                    padPruneDraftIconSources();
                });
            }
            fields.filter(f => f.id !== prefix + 'seed').forEach(f => {
                const el = document.getElementById(f.id);
                const label = document.querySelector('label[for="' + f.id + '"]') || el.closest('label');
                const reset = document.createElement('button');
                reset.type = 'button';
                reset.id = f.id + '-reset';
                reset.className = 'reset-hint material-symbols-outlined list-color-reset';
                reset.title = 'Reset to default';
                const title = label.querySelector('.binding-field-title') || label;
                reset.setAttribute('aria-label', 'Reset ' + title.textContent.replace(/\s*fx\s*$/, '').trim() + ' to default');
                reset.textContent = 'restart_alt';
                reset.addEventListener('click', event => {
                    event.preventDefault();
                    const fallback = typeof f.default === 'function' ? f.default() : f.default;
                    if (f.kind === 'color') padSetBindableColor(f.id, fallback === 'auto' ? '' : fallback);
                    else {
                        if (f.kind === 'checkbox') el.checked = fallback;
                        else el.value = String(fallback);
                        el.dispatchEvent(new Event(f.kind === 'checkbox' || el.tagName === 'SELECT' ? 'change' : 'input', { bubbles: true }));
                    }
                    sync();
                });
                label.appendChild(reset);
                el.addEventListener('input', syncResets);
                el.addEventListener('change', syncResets);
                if (f.kind === 'color') {
                    padInitBindableColor(el.closest('.bindable-color'));
                    el.addEventListener('input', syncColors);
                }
            });
            const foreground = document.getElementById('pad-edit-fg-color');
            if (!foreground.dataset.progressColorsInit) {
                foreground.dataset.progressColorsInit = '1';
                foreground.addEventListener('input', syncColors);
            }
            for (const name of ['layout', 'shape', 'inactive-style', 'order', 'gaps-linked', 'auto-fit'])
                input(name).addEventListener('change', sync);
            for (const name of ['min', 'max', 'units'])
                input(name).addEventListener('input', sync);
            for (let reference = 1; reference <= 3; reference++)
                input('ref-' + reference + '-value').addEventListener('input', sync);
            input('gap-x').addEventListener('input', () => {
                if (input('gaps-linked').checked) input('gap-y').value = input('gap-x').value;
            });
            input('gaps-linked').addEventListener('change', () => {
                if (input('gaps-linked').checked) input('gap-y').value = input('gap-x').value;
            });
            input('reshuffle').addEventListener('click', () => {
                const old = Number(input('seed').value) >>> 0;
                let next = Math.floor(Math.random() * 4294967296) >>> 0;
                if (next === old) next = (next + 1) >>> 0;
                input('seed').value = String(next);
                input('seed').dispatchEvent(new Event('input', { bubbles: true }));
            });
            input('preset').addEventListener('change', () => {
                const recipe = recipes[input('preset').value];
                input('preset').value = '';
                if (!recipe || !confirm('Apply this sample look? Unit styles, including series and inactive color bindings, will be replaced. Sources, range, inversion, unit count, and reference boundaries will be kept.')) return;
                const colors = Object.fromEntries(seriesFields.filter(f => f.kind === 'color').map(f =>
                    [f.id.slice(prefix.length), typeof f.default === 'function' ? f.default() : f.default]));
                setValues({ ...base, ...colors, ...recipe });
            });
        },
        build,
        refresh() {
            for (let source = 1; source <= 4; source++) setIcon(source, readIcon(source));
        },
        dispose() {
            for (let source = 1; source <= 4; source++) setIcon(source, null);
        }
    });
})();

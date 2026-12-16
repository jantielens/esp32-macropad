function namedColorsApply(colors) {
    namedColors = Object.assign(Object.create(null), colors);
    namedColorsVersion++;
    document.querySelectorAll('.bindable-color .bc-input').forEach(padRefreshBindableColor);
    if (document.getElementById('pad-grid')) padRenderGrid();
}

async function namedColorsLoad() {
    var response = await fetch('/api/component/named-colors/config');
    if (!response.ok) throw new Error('Unable to load named colors: HTTP ' + response.status);
    var colors = await response.json();
    if (!colors || typeof colors !== 'object' || Array.isArray(colors) ||
        Object.entries(colors).some(function(entry) {
            return !/^[a-z0-9_-]{1,24}$/.test(entry[0]) || !/^#[0-9a-f]{6}$/i.test(entry[1]);
        })) throw new Error('Invalid named colors response');
    namedColorsApply(colors);
    return colors;
}

function namedColorsAddRow(list, name, color, saved) {
    var row = document.createElement('div');
    row.className = 'named-color-row';
    var input = document.createElement('input');
    input.className = 'form-control';
    input.type = 'text';
    input.value = name;
    input.placeholder = 'media-bg';
    input.maxLength = 24;
    input.pattern = '[a-z0-9_\\-]{1,24}';
    input.required = true;
    input.readOnly = saved;
    input.setAttribute('aria-label', 'Color name');
    var picker = document.createElement('div');
    picker.className = 'bindable-color mb-0';
    var swatch = document.createElement('button');
    swatch.type = 'button';
    swatch.className = 'bc-swatch';
    swatch.setAttribute('aria-label', 'Choose color for ' + (name || 'new color'));
    var hex = document.createElement('input');
    hex.className = 'bc-input';
    hex.value = color.toUpperCase();
    hex.dataset.allowBindings = 'false';
    hex.pattern = '#[0-9a-fA-F]{6}';
    hex.maxLength = 7;
    hex.required = true;
    hex.setAttribute('aria-label', 'Hex color');
    picker.append(swatch, hex);
    var remove = document.createElement('button');
    remove.type = 'button';
    remove.className = 'btn btn-secondary btn-sm';
    remove.textContent = 'Delete';
    remove.addEventListener('click', function() {
        if (saved && !confirm('Delete ' + name + '? Remaining references will display bright magenta after saving.')) return;
        row.remove();
    });
    row.append(input, picker, remove);
    list.appendChild(row);
    padInitBindableColor(picker);
}

window.init_named_colors_fragment = async function() {
    var form = document.getElementById('named-colors-form');
    var list = document.getElementById('named-colors-list');
    var save = document.getElementById('named-colors-save');
    function setBusy(busy) {
        form.querySelectorAll('input, button').forEach(function(control) { control.disabled = busy; });
    }
    function render() {
        list.replaceChildren();
        Object.entries(namedColors).forEach(function(entry) {
            namedColorsAddRow(list, entry[0], entry[1], true);
        });
    }
    try {
        await namedColorsLoad();
        if (!form.isConnected) return;
        render();
        save.disabled = false;
    } catch (error) {
        showMessage(error.message, 'error');
        return;
    }
    document.getElementById('named-colors-add').addEventListener('click', function() {
        if (list.children.length >= 32) {
            showMessage('Use at most 32 named colors.', 'error');
            return;
        }
        namedColorsAddRow(list, '', '#263238', false);
        list.lastElementChild.querySelector('input').focus();
    });
    form.addEventListener('submit', async function(event) {
        event.preventDefault();
        if (save.disabled || !form.reportValidity()) return;
        padColorPopoverClose();
        setBusy(true);
        try {
            var colors = Object.create(null);
            Array.from(list.children).forEach(function(row) {
                var name = row.querySelector('input').value;
                if (Object.hasOwn(colors, name)) throw new Error('Duplicate color name: ' + name);
                colors[name] = row.querySelector('.bc-input').value.toUpperCase();
            });
            var response = await fetch('/api/component/named-colors/config', {
                method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(colors)
            });
            if (!response.ok) {
                var failure = await response.json();
                throw new Error(failure.error || failure.message || 'HTTP ' + response.status);
            }
            namedColorsApply(colors);
            render();
            showMessage('Named colors saved. References update on the device without a reboot.', 'success');
        } catch (error) {
            showMessage('Save failed: ' + error.message, 'error');
        } finally {
            setBusy(false);
        }
    });
};

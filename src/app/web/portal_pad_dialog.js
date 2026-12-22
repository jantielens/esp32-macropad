// portal_pad_dialog.js - Button edit dialog (open, save, clear, clipboard)
// Part of the ESP32 Macropad configuration portal.
// Bundled into portal_pad_editor.js during minification.

var padImageLibraryFiles = [];
// @portal-if HAS_IMAGE_LIBRARY
let padImageLibraryCache = null;
let padDialogSelectionGeneration = 0;
// @portal-endif

function padPopulateLocalImageOptions(selected, selectId = 'pad-edit-bg-image-path') {
    var select = document.getElementById(selectId);
    if (!select) return;
    select.replaceChildren();
    var empty = document.createElement('option');
    empty.value = ''; empty.textContent = '(none)'; select.appendChild(empty);
    padImageLibraryFiles.forEach(function (path) {
        var option = document.createElement('option');
        option.value = path; option.textContent = path; select.appendChild(option);
    });
    if (selected && !padImageLibraryFiles.includes(selected)) {
        const option = document.createElement('option');
        option.value = selected;
        option.textContent = selected + (selectId === 'pad-background-image' ? ' (unavailable)' : '');
        select.appendChild(option);
    }
    select.value = selected || '';
}

// @portal-if HAS_IMAGE_LIBRARY
function padLoadLocalImageOptions(selected, refresh = false, selectId = 'pad-edit-bg-image-path') {
    if (!deviceInfoCache || deviceInfoCache.has_image_library !== true) return Promise.resolve();
    const section = document.getElementById('pad-config-section');
    if (!padImageLibraryCache || padImageLibraryCache.section !== section)
        padImageLibraryCache = { section, files: null, request: null };
    const cache = padImageLibraryCache;
    if (refresh) cache.files = null;
    if (cache.files) padImageLibraryFiles = cache.files;
    padPopulateLocalImageOptions(selected, selectId);
    if (cache.files) return Promise.resolve();
    if (!cache.request) {
        cache.request = portalFileManagerClient.listAll('images', '/images')
            .then(async function (entries) {
                var files = entries.filter(function (entry) { return entry.type === 'file'; });
                for (var directory of entries.filter(function (entry) { return entry.type === 'directory'; })) {
                    var children = await portalFileManagerClient.listAll('images', directory.path);
                    files = files.concat(children.filter(function (entry) { return entry.type === 'file'; }));
                }
                cache.files = files.map(function (entry) { return entry.path; });
                return cache.files;
            })
            .finally(function () { cache.request = null; });
    }
    const page = padState.page;
    const layer = padState.selectedLayer;
    const col = padState.editCol;
    const row = padState.editRow;
    const generation = padDialogSelectionGeneration;
    const input = document.getElementById(selectId);
    const before = input ? input.value : '';
    const current = () => padImageLibraryCache === cache &&
        document.getElementById('pad-config-section') === section && padState.page === page &&
        (selectId === 'pad-background-image' ||
         (generation === padDialogSelectionGeneration && padState.selectedLayer === layer &&
          padState.editCol === col && padState.editRow === row));
    return cache.request
        .then(function (files) {
            if (!current()) return;
            padImageLibraryFiles = files;
            padPopulateLocalImageOptions(input.value !== before ? input.value : selected, selectId);
        })
        .catch(function (error) {
            if (!current()) return;
            if (selectId === 'pad-background-image') {
                showMessage(error.message, 'error');
                return;
            }
            var group = document.getElementById('pad-edit-local-image-group');
            if (group) group.style.display = 'none';
        });
}
// @portal-endif

function padConfirmChanged() {
    var enabled = document.getElementById('pad-edit-confirm').checked;
    document.getElementById('pad-edit-confirm-text-group').style.display = enabled ? '' : 'none';
}

function padDialogOpen(col, row) {
    // @portal-if HAS_IMAGE_LIBRARY
    padDialogSelectionGeneration++;
    // @portal-endif
    if (typeof padWorkspaceBeforeSelect === 'function') padWorkspaceBeforeSelect(col, row);
    padState.editCol = col;
    padState.editRow = row;

    // Refresh target screen dropdowns so pad names are current
    padPopulateScreenDropdown();
    // @portal-if HAS_SOUND_PLAYER
    padPopulateSoundDropdown();
    // @portal-endif

    // Sync device-level pad and button defaults from the DOM into padState so placeholders
    // are current. The Pad and Button Defaults form may live on a separate page; only
    // re-collect when it is actually mounted, otherwise keep the defaults already
    // loaded from the device API (padLoadButtonDefaultsFromDevice) so inherited
    // values/placeholders stay correct instead of falling back to firmware.
    if (document.getElementById('pad-def-border-width')) {
        padState.buttonDefaults = padCollectButtonDefaults();
    }
    if (!padState.buttonDefaults) padState.buttonDefaults = {};

    const inherited = typeof padFindTemplateButton === 'function' ? padFindTemplateButton(col, row) : null;
    const btn = padFindButton(col, row) || inherited || {};

    document.getElementById('pad-edit-label-top').value = padLabelToInput(btn.label_top);
    document.getElementById('pad-edit-label-center').value = padLabelToInput(btn.label_center);
    document.getElementById('pad-edit-label-bottom').value = padLabelToInput(btn.label_bottom);
    document.getElementById('pad-edit-reserve-label-slots').checked = !!btn.reserve_label_slots;
    document.getElementById('pad-edit-label-top-style').value = btn.label_top_style || '';
    document.getElementById('pad-edit-label-center-style').value = btn.label_center_style || '';
    document.getElementById('pad-edit-label-bottom-style').value = btn.label_bottom_style || '';
    // Set label style placeholders from pad defaults
    document.getElementById('pad-edit-label-top-style').placeholder = padState.buttonDefaults.label_top_style || 'font_size:24;align:left;mode:dot';
    document.getElementById('pad-edit-label-center-style').placeholder = padState.buttonDefaults.label_center_style || 'font_size:24;align:left;mode:dot';
    document.getElementById('pad-edit-label-bottom-style').placeholder = padState.buttonDefaults.label_bottom_style || 'font_size:24;align:left;mode:dot';
    ['top', 'center', 'bottom'].forEach(syncLabelStyleVisibility);

    // Button state
    var btnStateEl = document.getElementById('pad-edit-btn-state');
    btnStateEl.value = btn.btn_state || '';

    // Initialize bindable color components and set values
    document.querySelectorAll('.pad-edit-modal .bindable-color').forEach(padInitBindableColor);

    // Use pad defaults as fallback when button has no explicit color
    var effBg = padGetEffectiveDefault('bg_color');
    var effFg = padGetEffectiveDefault('fg_color');
    var effBorder = padGetEffectiveDefault('border_color');
    document.getElementById('pad-edit-bg-opacity').value =
        btn.bg_color === undefined || btn.bg_color === null || btn.bg_color === '' ? '' : padButtonBgOpacity(btn);
    padSetBindableColor('pad-edit-bg-color', btn.bg_color || effBg);
    padSetBindableColor('pad-edit-fg-color', btn.fg_color || effFg);
    padSetBindableColor('pad-edit-border-color', btn.border_color || effBorder);

    var effBw = padGetEffectiveDefault('border_width');
    var effCr = padGetEffectiveDefault('corner_radius');
    var effCp = padGetEffectiveDefault('content_pad');
    document.getElementById('pad-edit-border-width').value = (btn.border_width !== undefined) ? btn.border_width : effBw;
    document.getElementById('pad-edit-corner-radius').value = (btn.corner_radius !== undefined) ? btn.corner_radius : effCr;
    document.getElementById('pad-edit-content-pad').value = (btn.content_pad !== undefined) ? btn.content_pad : effCp;
    // Set placeholders to show what the pad default is
    document.getElementById('pad-edit-border-width').placeholder = effBw;
    document.getElementById('pad-edit-corner-radius').placeholder = effCr;
    document.getElementById('pad-edit-content-pad').placeholder = effCp;
    document.getElementById('pad-edit-ui-offset').value = btn.ui_offset || '';
    document.getElementById('pad-edit-button-shadow').value = btn.button_shadow || 'inherit';

    // Update reset-hint visibility for appearance fields
    padUpdateResetHints();

    // Populate col_span / row_span dropdowns based on available space
    const maxCs = padState.cols - col;
    const maxRs = padState.rows - row;
    const csSel = document.getElementById('pad-edit-col-span');
    const rsSel = document.getElementById('pad-edit-row-span');
    csSel.innerHTML = '';
    rsSel.innerHTML = '';
    for (let i = 1; i <= maxCs; i++) {
        const o = document.createElement('option');
        o.value = i; o.textContent = i;
        if (i === (btn.col_span || 1)) o.selected = true;
        csSel.appendChild(o);
    }
    for (let i = 1; i <= maxRs; i++) {
        const o = document.createElement('option');
        o.value = i; o.textContent = i;
        if (i === (btn.row_span || 1)) o.selected = true;
        rsSel.appendChild(o);
    }

    // Tap actions (array of up to 3)
    actionEditorListLoad(padActionPrefixes('tap'), btn.actions || []);

    // Long-press actions (array of up to 3)
    actionEditorListLoad(padActionPrefixes('lp'), btn.lp_actions || []);

    document.getElementById('pad-edit-confirm').checked = !!btn.confirm && !btn.widget_type;
    document.getElementById('pad-edit-confirm-text').value = btn.confirm_text || '';
    padConfirmChanged();

    // Image background
    var localImageGroup = document.getElementById('pad-edit-local-image-group');
    if (localImageGroup) localImageGroup.style.display = 'none';
    padPopulateLocalImageOptions(btn.bg_image_path || '');
    // @portal-if HAS_IMAGE_LIBRARY
    if (localImageGroup && deviceInfoCache.has_image_library === true) localImageGroup.style.display = '';
    padLoadLocalImageOptions(btn.bg_image_path || '');
    // @portal-endif
    document.getElementById('pad-edit-bg-image-binding').value =
        btn.bg_image_path && btn.bg_image_path.indexOf('[') !== -1 ? btn.bg_image_path : '';
    document.getElementById('pad-edit-bg-image-url').value = btn.bg_image_url || '';
    document.getElementById('pad-edit-bg-image-user').value = btn.bg_image_user || '';
    updateWriteOnlySecretField('pad-edit-bg-image-password',
        'pad-edit-bg-image-password-status', btn.bg_image_password_set === true,
        'Not configured.', 'password');
    document.getElementById('pad-edit-bg-image-password').value = btn.bg_image_password || '';
    document.getElementById('pad-edit-bg-image-interval').value = (btn.bg_image_interval_ms !== undefined) ? btn.bg_image_interval_ms : 0;
    document.getElementById('pad-edit-bg-image-scale').value = btn.bg_image_fit || 'fill-center';
    document.getElementById('pad-edit-image-section').open = !!btn.bg_image_path;
    document.getElementById('pad-edit-camera-feed-section').open = !!btn.bg_image_url;
    document.getElementById('pad-edit-background-image-section').open =
        !!(btn.bg_image_path || btn.bg_image_url || btn.bg_image_fit);

    // Icon
    padSetBindableColor('pad-edit-icon-color', btn.icon_color || padGetEffectiveDefault('icon_color') || 'auto');
    document.getElementById('pad-edit-icon-badge-padding').value =
        btn.icon_badge_padding ?? (padGetEffectiveDefault('icon_badge_padding') === '' ? 0 : padGetEffectiveDefault('icon_badge_padding'));
    padSetBindableColor('pad-edit-icon-badge-color',
        btn.icon_badge_color || padGetEffectiveDefault('icon_badge_color'));
    padIconEditorSetDraft(btn.icon || null);
    document.getElementById('pad-edit-icon-section').open = !!btn.icon;
    document.getElementById('pad-edit-icon-scale').value = (btn.icon_scale_pct !== undefined) ? btn.icon_scale_pct : 0;
    document.getElementById('pad-edit-icon-position').value =
        btn.icon_position || padGetEffectiveDefault('icon_position') || 'left';

    // Widget type
    padWidgetSelectType(document.getElementById('pad-edit-widget-type'), btn.widget_type);
    document.getElementById('pad-edit-content-layout').value = btn.widget_position || 'right';
    document.getElementById('pad-edit-rocker-group-layout').value = btn.rocker_group_layout || 'center';
    document.getElementById('pad-edit-group-width').value = btn.group_size_pct || 0;
    document.getElementById('pad-edit-overlay-backdrop').checked = btn.overlay_backdrop === true;
    padFillLoad(btn);
    padWidgetTypeChanged();

    padWidgetEditorsLoad(btn);

    document.getElementById('pad-edit-disable-pad-swipes').checked = btn.widget_disable_pad_swipes === true;

    padRefreshWidgetEditor();
    document.getElementById('pad-edit-overlay').style.display = 'flex';
    if (typeof padWorkspaceAfterSelect === 'function') padWorkspaceAfterSelect();

    // Enable paste button if clipboard has content
    document.getElementById('pad-edit-paste').disabled = !padState.btnClipboard;

    if (typeof padRefreshMaxlenWarning === 'function') padRefreshMaxlenWarning();

    padDialogMountLocalPreviews();
}

function padDialogRefreshFieldErrors(error) {
    const root = document.getElementById('pad-editor-root');
    const overlay = root && root.querySelectorAll ? root : document.getElementById('pad-edit-overlay');
    if (!overlay || !overlay.querySelectorAll) return;
    const fieldIds = error && error.fieldIds || [];
    overlay.querySelectorAll('input, select, textarea').forEach(input => {
        let relevant = !input.disabled;
        for (let parent = input; parent && parent !== overlay; parent = parent.parentElement) {
            if (parent.style && parent.style.display === 'none' && !(parent.dataset && (parent.dataset.buttonTab || parent.dataset.padTab))) relevant = false;
        }
        const invalid = relevant && (fieldIds.includes(input.id) || input.validity && !input.validity.valid);
        input.classList.toggle('pad-field-error', Boolean(invalid));
        if (invalid || input.classList.contains('binding-error')) input.setAttribute('aria-invalid', 'true');
        else input.removeAttribute('aria-invalid');
    });
}

function padDialogShowValidationError(message) {
    const alert = document.getElementById('pad-edit-validation-error');
    if (!alert) return;
    padDialogRefreshFieldErrors(message);
    alert.dataset.kind = 'error';
    alert.setAttribute('role', 'alert');
    document.getElementById('pad-edit-validation-help').hidden = true;
    const dismiss = document.getElementById('pad-edit-validation-dismiss');
    dismiss.setAttribute('aria-label', 'Dismiss error');
    dismiss.title = 'Dismiss error';
    document.getElementById('pad-edit-validation-message').textContent = message.message || message;
    alert.style.display = '';
    ['pad-action-controls', 'pad-workspace-mobile-save', 'pad-workspace-back'].forEach(function(id) {
        const control = document.getElementById(id);
        if (control) control.inert = true;
    });
}

function padDialogFocusValidationError(error) {
    const input = document.getElementById((error.fieldIds || [])[0]);
    if (!input) return;
    for (let parent = input.parentElement; parent; parent = parent.parentElement) {
        if (parent.tagName === 'DETAILS') parent.open = true;
        if (parent.dataset && parent.dataset.buttonTab && typeof padWorkspace !== 'undefined' && padWorkspace) {
            padWorkspace.tab = parent.dataset.buttonTab;
            padWorkspaceRenderTabs();
        }
    }
    if (input.focus) input.focus();
}

function padDialogDismissValidationError() {
    const alert = document.getElementById('pad-edit-validation-error');
    if (alert && alert.dataset.kind === 'warning') {
        padDismissMaxlenWarning();
        return;
    }
    if (alert) {
        alert.style.display = 'none';
        delete alert.dataset.kind;
    }
    ['pad-action-controls', 'pad-workspace-mobile-save', 'pad-workspace-back'].forEach(function(id) {
        const control = document.getElementById(id);
        if (control) control.inert = false;
    });
    if (typeof padRefreshMaxlenWarning === 'function') padRefreshMaxlenWarning();
}

function padDialogClearValidationError() {
    const alert = document.getElementById('pad-edit-validation-error');
    if (alert && alert.dataset.kind === 'warning') {
        padDialogRefreshFieldErrors();
        if (typeof padRefreshMaxlenWarning === 'function') padRefreshMaxlenWarning();
        return;
    }
    const message = document.getElementById('pad-edit-validation-message');
    if (message) message.textContent = '';
    padDialogRefreshFieldErrors();
    padDialogDismissValidationError();
}

function padDialogBuildButton() {
    const col = padState.editCol;
    const row = padState.editRow;

    // Build new button object — only include fields with values
    const btn = { col: col, row: row };

    const cs = parseInt(document.getElementById('pad-edit-col-span').value);
    const rs = parseInt(document.getElementById('pad-edit-row-span').value);
    if (cs > 1) btn.col_span = cs;
    if (rs > 1) btn.row_span = rs;

    const lt = padLabelFromInput('pad-edit-label-top');
    const lc = padLabelFromInput('pad-edit-label-center');
    const lb = padLabelFromInput('pad-edit-label-bottom');
    if (lt) btn.label_top = lt;
    if (lc) btn.label_center = lc;
    if (lb) btn.label_bottom = lb;
    if (document.getElementById('pad-edit-reserve-label-slots').checked) btn.reserve_label_slots = true;

    const lts = document.getElementById('pad-edit-label-top-style').value.trim();
    const lcs = document.getElementById('pad-edit-label-center-style').value.trim();
    const lbs = document.getElementById('pad-edit-label-bottom-style').value.trim();
    if (lts) btn.label_top_style = lts;
    if (lcs) btn.label_center_style = lcs;
    if (lbs) btn.label_bottom_style = lbs;

    // Only store appearance values that differ from the effective device default,
    // so that changing device-level pad and button defaults propagates to existing buttons.
    var _bg = padGetBindableColor('pad-edit-bg-color');
    var opacity = padOpacityCheck(document.getElementById('pad-edit-bg-opacity').value);
    if (opacity.error) throw Object.assign(new Error(opacity.error), { fieldIds: ['pad-edit-bg-color'] });
    if (opacity.value !== null || (_bg && _bg !== padGetEffectiveDefault('bg_color'))) {
        btn.bg_color = _bg || padGetEffectiveDefault('bg_color');
        btn.bg_opacity = opacity.value === null ? padEffectiveBgOpacity() : opacity.value;
    }
    var _fg = padGetBindableColor('pad-edit-fg-color');
    if (_fg && _fg !== padGetEffectiveDefault('fg_color')) btn.fg_color = _fg;
    var _bc = padGetBindableColor('pad-edit-border-color');
    if (_bc && _bc !== padGetEffectiveDefault('border_color')) btn.border_color = _bc;

    const bw = document.getElementById('pad-edit-border-width').value.trim();
    var effBw = padGetEffectiveDefault('border_width');
    if (bw && bw !== effBw) btn.border_width = bw;
    const cr = document.getElementById('pad-edit-corner-radius').value.trim();
    var effCr = padGetEffectiveDefault('corner_radius');
    if (cr && cr !== effCr) btn.corner_radius = cr;
    const cp = document.getElementById('pad-edit-content-pad').value.trim();
    var effCp = padGetEffectiveDefault('content_pad');
    if (cp && cp !== effCp) btn.content_pad = cp; else delete btn.content_pad;
    const uiOffset = document.getElementById('pad-edit-ui-offset').value.trim();
    if (uiOffset) { btn.ui_offset = uiOffset; } else { delete btn.ui_offset; }
    const buttonShadow = document.getElementById('pad-edit-button-shadow').value || 'inherit';
    if (buttonShadow !== 'inherit') btn.button_shadow = buttonShadow;

    // Tap actions (array)
    const selectedType = document.getElementById('pad-edit-widget-type').value;
    const widgetEditor = padWidgetEditor(selectedType);
    if (selectedType && (!widgetEditor || widgetEditor.supported === false)) {
        throw Object.assign(new Error('This widget is not supported on this device. Choose a supported widget or remove it before editing this button.'), {
            fieldIds: ['pad-edit-widget-type']
        });
    }
    const wtype = selectedType;
    if (wtype) {
        if ((wtype === 'rocker' || wtype === 'numericrocker') &&
            document.getElementById('pad-edit-rocker-group-layout').value === 'beside')
            btn.rocker_group_layout = 'beside';
        const position = document.getElementById('pad-edit-content-layout').value;
        if (position !== 'right') btn.widget_position = position;
        if (document.getElementById('pad-edit-overlay-backdrop').checked) btn.overlay_backdrop = true;
        const size = Number(document.getElementById('pad-edit-group-width').value);
        if (!Number.isInteger(size) || (size !== 0 && (size < 10 || size > 90))) {
            document.getElementById('pad-edit-group-width-group').style.display = '';
            throw Object.assign(new Error('Labels and icon size must be 0 (auto) or a whole number from 10 to 90.'), { fieldIds: ['pad-edit-group-width'] });
        }
        if (size) btn.group_size_pct = size;
    }
    padFillBuild(btn, wtype);
    const actionPolicy = widgetEditor ? widgetEditor.actions : { tap: true, longPress: true };
    var tapArr = wtype && actionPolicy.buildTap ? actionPolicy.buildTap()
        : actionPolicy.tap ? actionEditorListBuild(padActionPrefixes('tap')) : [];
    if (tapArr.length) btn.actions = tapArr;

    // Long-press actions (array)
    var lpArr = actionPolicy.longPress ? actionEditorListBuild(padActionPrefixes('lp')) : [];
    if (lpArr.length) btn.lp_actions = lpArr;

    if (document.getElementById('pad-edit-confirm').checked) {
        btn.confirm = true;
        const confirmText = document.getElementById('pad-edit-confirm-text').value.trim();
        if (confirmText) btn.confirm_text = confirmText;
    }

    // Image background
    const imgUrl = document.getElementById('pad-edit-bg-image-url').value.trim();
    const localImageBinding = document.getElementById('pad-edit-bg-image-binding').value.trim();
    const localImagePath = document.getElementById('pad-edit-bg-image-path').value;
    if (localImageBinding) btn.bg_image_path = localImageBinding;
    else if (localImagePath) btn.bg_image_path = localImagePath;
    const imageFit = document.getElementById('pad-edit-bg-image-scale').value;
    if (imageFit && imageFit !== 'fill-center') btn.bg_image_fit = imageFit;
    if (imgUrl) {
        btn.bg_image_url = imgUrl;
        const imgUser = document.getElementById('pad-edit-bg-image-user').value.trim();
        const imgPass = document.getElementById('pad-edit-bg-image-password').value;
        const dynamicImage = typeof bindingTokenize === 'function' && bindingTokenize(imgUrl).length > 0;
        if (dynamicImage && (imgUser || imgPass)) {
            throw new Error('Image URL bindings do not support authentication. Clear Auth User and Auth Password.');
        }
        if (imgUser) btn.bg_image_user = imgUser;
        if (imgPass) btn.bg_image_password = imgPass;
        else if (!dynamicImage) {
            const previous = padFindButton(col, row);
            if (previous && previous.bg_image_password_set) btn.bg_image_password_set = true;
        }
        const imgInterval = parseInt(document.getElementById('pad-edit-bg-image-interval').value);
        if (!isNaN(imgInterval) && imgInterval >= 0) btn.bg_image_interval_ms = imgInterval;
    }

    // Icon
    const icon = padIconEditorReadDraft();
    if (icon) btn.icon = icon;
    else delete btn.icon;

    const iconColor = padGetBindableColor('pad-edit-icon-color');
    if (iconColor && iconColor !== (padGetEffectiveDefault('icon_color') || 'auto'))
        btn.icon_color = iconColor;
    const badgeInput = document.getElementById('pad-edit-icon-badge-padding');
    const badgePadding = Number(badgeInput.value);
    if (badgeInput.value === '' || !Number.isInteger(badgePadding) || badgePadding < 0 || badgePadding > 64)
        throw new Error('Badge padding must be a whole number from 0 to 64');
    const defaultBadgePadding = padGetEffectiveDefault('icon_badge_padding');
    if (badgePadding !== Number(defaultBadgePadding === '' ? 0 : defaultBadgePadding))
        btn.icon_badge_padding = badgePadding;
    const badgeColor = padGetBindableColor('pad-edit-icon-badge-color');
    if (badgeColor && badgeColor !== padGetEffectiveDefault('icon_badge_color'))
        btn.icon_badge_color = badgeColor;

    // Icon scale
    const iconScale = parseInt(document.getElementById('pad-edit-icon-scale').value);
    if (!isNaN(iconScale) && iconScale > 0 && iconScale <= 250) btn.icon_scale_pct = iconScale;

    // Icon position (only relevant when icon is set)
    if (icon) {
        const iconPos = document.getElementById('pad-edit-icon-position').value;
        if (iconPos && iconPos !== (padGetEffectiveDefault('icon_position') || 'left')) btn.icon_position = iconPos;
    }

    // Widget type
    if (wtype) {
        btn.widget_type = wtype;
        const editor = padWidgetEditor(wtype);
        if (editor) padWidgetEditorBuild(btn, editor);
        if (editor && editor.inputNavigation) {
            btn.widget_disable_pad_swipes = document.getElementById('pad-edit-disable-pad-swipes').checked;
        }
    }

    // Button state
    const btnState = document.getElementById('pad-edit-btn-state').value.trim();
    if (btnState) btn.btn_state = btnState;

    return btn;
}

function padDialogValidateButton(btn) {
    const overlay = document.getElementById('pad-edit-overlay');
    const activeType = document.getElementById('pad-edit-widget-type').value;
    const sectionOwners = new Map();
    padWidgetEditors.forEach(editor => editor.sections.forEach(section => { sectionOwners.set(section.id, editor); }));
    if (overlay && overlay.querySelectorAll) overlay.querySelectorAll('input[type="number"]').forEach(input => {
        let parent = input;
        let relevant = !input.disabled;
        while (parent && parent !== overlay) {
            const owner = sectionOwners.get(parent.id);
            if (owner && (owner.type !== activeType || owner.supported === false)) relevant = false;
            if (parent.style && parent.style.display === 'none' && !(parent.dataset && parent.dataset.buttonTab)) relevant = false;
            parent = parent.parentElement;
        }
        if (relevant && input.validity && !input.validity.valid) {
            const label = overlay.querySelector('label[for="' + input.id + '"]');
            throw Object.assign(new Error((label ? label.textContent.trim() : input.id) + ': ' + input.validationMessage), { fieldIds: [input.id] });
        }
    });
    const others = padState.buttons.filter(function(button) { return button.col !== btn.col || button.row !== btn.row; });
    const existing = padState.buttons.some(button => button.col === btn.col && button.row === btn.row);
    if (!existing && padState.mainButtons.length + padState.overlayButtons.length >= padMaxButtons()) {
        throw Object.assign(new Error('Combined Main and Overlay button limit reached (' + padMaxButtons() + ')'), {
            fieldIds: ['pad-edit-col-span', 'pad-edit-row-span'],
        });
    }
    if (typeof padCanSpanFit === 'function' && !padCanSpanFit(btn.col, btn.row, btn.col_span || 1, btn.row_span || 1, others)) {
        throw Object.assign(new Error('Button span exceeds the pad or overlaps another button'), { fieldIds: ['pad-edit-col-span', 'pad-edit-row-span'] });
    }

    // Validate all binding fields before accepting
    if (typeof bindingValidateDialog === 'function') {
        var bvResult = bindingValidateDialog();
        if (!bvResult.valid) {
            throw Object.assign(new Error(bvResult.count + ' binding error' +
                (bvResult.count > 1 ? 's' : '') + ' - check highlighted fields'), { fieldIds: bvResult.fieldIds || [] });
        }
    }
}

function padDialogClear() {
    const col = padState.editCol;
    const row = padState.editRow;
    padState.buttons = padState.buttons.filter(b => !(b.col === col && b.row === row));
    if (typeof padWorkspaceClearButton === 'function') padWorkspaceClearButton(col, row);
    padMarkDirty();
    padWorkspaceReturn();
    padRenderGrid({}); // Reconcile positions without rebuilding unchanged previews.
}

function padPreviewEsc(s) {
    return String(s == null ? '' : s)
        .replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
}

function padDialogLocalPreviewField(id) {
    const editor = padWidgetEditor(document.getElementById('pad-edit-widget-type').value);
    const field = editor && editor.fields.concat(editor.previewFields || []).find(field => field.id === id);
    if (field?.preview) field.preview();
}

function padDialogMountLocalPreviews() {
    const overlay = document.getElementById('pad-edit-overlay');
    if (!overlay || overlay._localPreviewsHooked) return;
    overlay._localPreviewsHooked = true;
    const refresh = event => padDialogLocalPreviewField(event.target.id);
    overlay.addEventListener('input', refresh);
    overlay.addEventListener('change', refresh);
}

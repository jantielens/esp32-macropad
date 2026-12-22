// portal_fragment_init.js — Init functions called by portal_nav.js after fragment load.
// Convention: window['init_' + itemId.replace(/-/g, '_') + '_fragment']()
// Each function populates fragment fields and attaches event listeners.
//
// Note: window.registerConfigFields() and window.__extra_config_fields are
// defined in portal_core.js (always-on, first chunk) so device-class chunks
// that load before the shell chunk can register fields at module top-level.

// ============================================================================
// Shared: config save helper (no FormData needed)
// ============================================================================

/**
 * Gather config fields from the current DOM and save to /api/config.
 *
 * Saves are always sent with no_reboot=1 — the device never reboots from
 * a per-fragment Save click. Settings that require a reboot to take effect
 * surface a global pending-reboot banner via setPendingReboot(); the user
 * can batch several changes and click "Reboot Now" once at the end.
 *
 * @param {boolean|Function} requiresReboot - Whether saving needs a reboot.
 *   A function receives the submitted config and returns true when a reboot
 *   is needed; the pending-reboot banner appears after a successful save.
 */
async function saveFragmentConfig(requiresReboot, fieldNames, validateFields) {
    // Build config from DOM elements that exist in the current fragment
    var config = {};
    var fields = [
        'wifi_ssid', 'wifi_password', 'wifi_failure_mode', 'ap_password',
        'device_name', 'timezone', 'fixed_ip',
        'subnet_mask', 'gateway', 'dns1', 'dns2',
        'operating_mode', 'duty_cycle_wake_seconds',
        'portal_idle_timeout_seconds', 'wifi_backoff_max_seconds',
        // @portal-if HAS_BLE
        'ble_burst_count', 'ble_adv_interval_ms',
        // @portal-endif
        'basic_auth_enabled', 'basic_auth_username', 'basic_auth_password',
        // @portal-if HAS_MCP
        'mcp_enabled', 'mcp_control_enabled', 'mcp_authoring_enabled',
        // @portal-endif
        // @portal-if HAS_USB_HID || HAS_BLE_HID
        'keyboard_transport', 'keyboard_layout',
        // @portal-endif
        // @portal-if HAS_AUDIO
        'audio_volume', 'audio_idle_mute', 'audio_wake_delay_ms', 'tap_beep', 'lp_beep',
        // @portal-endif
        // @portal-if HAS_DISPLAY
        'backlight_brightness', 'display_rotation',
        'screen_saver_enabled', 'screen_saver_timeout_seconds',
        'screen_saver_fade_out_ms', 'screen_saver_fade_in_ms',
        'screen_saver_wake_on_touch',
        'idle_screen_enabled', 'idle_screen_timeout_seconds', 'idle_screen_pad',
        // @portal-endif
    ];
    // Merge any keys contributed by device-class modules (e.g. e-paper).
    if (window.__extra_config_fields && window.__extra_config_fields.length) {
        fields = fields.concat(window.__extra_config_fields);
    }
    if (fieldNames) fields = fieldNames;
    fields.forEach(function (name) {
        // Radio groups: pick the checked option (if any).
        var radios = document.querySelectorAll('input[type="radio"][name="' + name + '"]');
        if (radios.length > 0) {
            var checked = document.querySelector('input[type="radio"][name="' + name + '"]:checked');
            if (checked && !checked.disabled) config[name] = checked.value;
            return;
        }
        var el = document.querySelector('[name="' + name + '"]');
        if (!el || el.disabled) return;
        if (el.type === 'checkbox') {
            config[name] = el.checked;
        } else {
            config[name] = el.value;
        }
    });

    var level = config.audio_volume !== undefined ? 'volume' :
        config.backlight_brightness !== undefined ? 'brightness' : null;
    if (level) {
        delete config[level === 'volume' ? 'audio_volume' : 'backlight_brightness'];
        config['save_current_' + level] = true;
        try {
            if (liveLevelRequests[level]) await liveLevelRequests[level];
            var currentResponse = await fetch('/api/config');
            if (!currentResponse.ok) throw new Error('Failed to read current ' + level);
            var currentConfig = await currentResponse.json();
            var currentValue = level === 'volume' ? currentConfig.current_audio_volume : currentConfig.current_backlight_brightness;
            if (currentValue !== undefined) {
                var currentSlider = document.getElementById(level === 'volume' ? 'audio_volume' : 'backlight_brightness');
                var currentLabel = document.getElementById(level === 'volume' ? 'audio_volume_value' : 'brightness-value');
                if (currentSlider) currentSlider.value = currentValue;
                if (currentLabel) currentLabel.textContent = currentValue;
            }
        } catch (error) {
            showMessage('Error updating ' + level + ': ' + error.message, 'error');
            return;
        }
    }

    // Validate
    var validation = validateConfig(config);
    if (validation.valid && validateFields) validation = validateFields(config);
    if (!validation.valid) {
        showMessage(validation.message, 'error');
        return;
    }

    try {
        var response = await fetch('/api/config?no_reboot=1', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(config)
        });
        var result = await response.json();
        if (!response.ok) throw new Error(result.message || 'Failed to save configuration');
        if (result.success) {
            if (level) await loadConfig();
            if (config.operating_mode !== undefined && window.deviceConfig) {
                window.deviceConfig.operating_mode = config.operating_mode;
            }
            if (window.deviceConfig && (config.ha_url !== undefined || config.ha_token !== undefined)) {
                if (config.ha_url !== undefined) window.deviceConfig.ha_url = config.ha_url;
                if (config.ha_token && config.ha_token.trim()) window.deviceConfig.ha_token_set = true;
                if (typeof bindingToolsRefresh === 'function') bindingToolsRefresh();
            }
            var needsReboot = typeof requiresReboot === 'function' ? requiresReboot(config) : requiresReboot;
            if (config.display_rotation !== undefined && window.deviceConfig) {
                window.deviceConfig.display_rotation = Number(config.display_rotation);
            }
            // @portal-if HAS_USB_HID || HAS_BLE_HID
            if (window.deviceConfig && (config.keyboard_transport !== undefined || config.keyboard_layout !== undefined)) {
                if (config.keyboard_transport !== undefined) window.deviceConfig.keyboard_transport = config.keyboard_transport;
                if (config.keyboard_layout !== undefined) window.deviceConfig.keyboard_layout = config.keyboard_layout;
                updateKeyboardTransportSetting();
            }
            // @portal-endif
            if (needsReboot) {
                // Banner is the user feedback — skip the toast so it doesn't
                // cover the freshly-appeared "reboot required" banner.
                if (typeof setPendingReboot === 'function') setPendingReboot();
            } else {
                showMessage('Configuration saved', 'success');
            }
            return true;
        } else {
            showMessage(result.message || 'Failed to save configuration', 'error');
        }
    } catch (error) {
        showMessage('Error saving: ' + error.message, 'error');
    }
}

/**
 * Wire loadConfig() + a save button for the common config-fragment pattern.
 * @param {string} saveBtnId - ID of the save button element
 * @param {boolean|Function} requiresReboot - Whether this fragment's settings
 *   need a reboot; a function can inspect the submitted config.
 */
function initConfigFragment(saveBtnId, requiresReboot, fieldNames) {
    loadConfig();
    var btn = document.getElementById(saveBtnId);
    if (btn) btn.addEventListener('click', function () { return saveFragmentConfig(requiresReboot, fieldNames); });
}

// ============================================================================
// Welcome
// ============================================================================

window.init_welcome_fragment = function () {
    // Render hero card when a board-defined primary category is active
    var primary = window._portalPrimary;
    var heroEl = document.getElementById('welcome-hero-card');
    if (primary && primary.fragment && heroEl) {
        heroEl.innerHTML =
            '<div class="card mb-3 hero-card">' +
            '<div class="card-body text-center">' +
            portalCategoryIcon(primary.category) +
            '<h4>' + escAttr(primary.label || primary.category) + '</h4>' +
            '<a href="#' + encodeURIComponent(primary.fragment) + '" class="btn btn-primary">Open</a>' +
            '</div></div>';
        heroEl.classList.remove('d-none');
    }

    // Populate status cards from /api/health and /api/info
    getDeviceInfo().then(function (info) {
        if (!info) return;
        var el;
        el = document.getElementById('welcome-firmware');
        if (el) el.textContent = info.version || '—';
        el = document.getElementById('welcome-firmware-detail');
        if (el) el.textContent = info.chip_model || '';
    });

    fetchHealthOnce().then(function (h) {
        if (!h) return;
        var el;
        el = document.getElementById('welcome-wifi-status');
        if (el) el.textContent = h.ip_address ? 'Connected' : 'Disconnected';
        el = document.getElementById('welcome-wifi-detail');
        if (el && h.wifi_rssi) el.textContent = h.wifi_rssi + ' dBm';
        el = document.getElementById('welcome-ip-address');
        if (el) el.textContent = h.ip_address || 'Not connected';
        el = document.getElementById('welcome-ip-detail');
        if (el) el.textContent = h.ip_address ? 'Network address' : '';
        el = document.getElementById('welcome-uptime');
        if (el && h.uptime_seconds != null) {
            var s = h.uptime_seconds;
            var d = Math.floor(s / 86400); s %= 86400;
            var hr = Math.floor(s / 3600); s %= 3600;
            var m = Math.floor(s / 60);
            el.textContent = (d > 0 ? d + 'd ' : '') + hr + 'h ' + m + 'm';
        }
    });
};

// ============================================================================
// WiFi
// ============================================================================

window.init_wifi_fragment = function () {
    initConfigFragment('wifi-save-btn', true);
    // Show setup notice if in AP mode
    if (typeof portalMode !== 'undefined' && portalMode === 'core') {
        var notice = document.getElementById('setup-notice');
        if (notice) notice.style.display = 'block';
    }
};

// ============================================================================
// Setup wizard (AP-mode first-boot onboarding)
// ============================================================================
//
// Single-card form that combines wifi credentials with optional friendly
// name, portal auth, and static IP. Submits everything in one POST and
// reboots immediately — the deferred-reboot banner is not used here because
// onboarding is a one-shot hand-off, not iterative tweaking.

window.init_setup_fragment = function () {
    loadConfig();  // pre-fill device_name (and ssid if already set)

    // Checkbox → reveal/hide the corresponding field group.
    function wireToggle(checkboxId, groupId) {
        var cb = document.getElementById(checkboxId);
        var group = document.getElementById(groupId);
        if (!cb || !group) return;
        cb.addEventListener('change', function () {
            group.style.display = cb.checked ? '' : 'none';
        });
    }
    wireToggle('setup_enable_auth', 'setup-auth-fields');
    wireToggle('setup_use_static_ip', 'setup-static-ip-fields');

    var btn = document.getElementById('setup-save-btn');
    if (btn) btn.addEventListener('click', saveSetupWizard);
};

async function saveSetupWizard() {
    var ssid = (document.getElementById('wifi_ssid') || {}).value || '';
    if (!ssid.trim()) {
        showMessage('WiFi network name is required', 'error');
        return;
    }

    var authOn = !!(document.getElementById('setup_enable_auth') || {}).checked;
    var staticIpOn = !!(document.getElementById('setup_use_static_ip') || {}).checked;
    var nameEl = document.getElementById('device_name');
    var newDeviceName = nameEl ? nameEl.value : null;

    // Build payload: always include wifi + device_name; include auth / static
    // IP fields only when their gating checkbox is on. Unchecked groups are
    // simply omitted so the server keeps its existing defaults rather than
    // forcing us to send no-op clearing values (which would also trip the
    // AP-mode basic-auth security guard for non-first-boot sessions).
    var config = {
        wifi_ssid: ssid,
        wifi_password: (document.getElementById('wifi_password') || {}).value || '',
        device_name: newDeviceName || ''
    };
    if (authOn) {
        config.basic_auth_enabled = true;
        config.basic_auth_username = (document.getElementById('basic_auth_username') || {}).value || '';
        config.basic_auth_password = (document.getElementById('basic_auth_password') || {}).value || '';
    }
    if (staticIpOn) {
        config.fixed_ip    = (document.getElementById('fixed_ip')    || {}).value || '';
        config.subnet_mask = (document.getElementById('subnet_mask') || {}).value || '';
        config.gateway     = (document.getElementById('gateway')     || {}).value || '';
        config.dns1        = (document.getElementById('dns1')        || {}).value || '';
        config.dns2        = (document.getElementById('dns2')        || {}).value || '';
    }

    // Show reboot dialog up-front; if a friendly name was set, the dialog
    // will direct the user to http://<sanitized>.local after the device
    // comes back on the configured WiFi.
    showRebootDialog({
        title: 'Saving Configuration',
        message: 'Connecting to WiFi...',
        context: 'save',
        newDeviceName: newDeviceName
    });

    try {
        // No no_reboot=1 — we want the device to reboot now.
        var response = await fetch('/api/config', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(config)
        });
        if (!response.ok) {
            // Try to surface the server-provided message (e.g. the AP-mode
            // basic-auth guard's 403) rather than a generic fallback.
            var serverMsg = null;
            try {
                var body = await response.json();
                if (body && body.message) serverMsg = body.message;
            } catch (_) { /* non-JSON body — fall through */ }
            throw new Error(serverMsg || ('HTTP ' + response.status));
        }
        // Success path: the reboot dialog's reconnection poller handles the
        // rest (network switch + redirect to mDNS hostname).
    } catch (error) {
        // In AP mode the TCP connection often drops mid-response as the
        // device starts rebooting — that's normal and the reboot dialog
        // already shows the manual reconnect instructions for that case.
        if (!String(error.message).match(/Failed to fetch|NetworkError/)) {
            var overlay = document.getElementById('reboot-overlay');
            if (overlay) overlay.style.display = 'none';
            showMessage('Error saving: ' + error.message, 'error');
        }
    }
}

// ============================================================================
// Device Name
// ============================================================================

window.init_device_name_fragment = function () {
    initConfigFragment('device-name-save-btn', true);
};

// ============================================================================
// Network (static IP + security)
// ============================================================================

window.init_network_fragment = function () {
    initConfigFragment('network-save-btn', true);
    var secBtn = document.getElementById('security-save-btn');
    if (secBtn) secBtn.addEventListener('click', function () { saveFragmentConfig(true); });
};

// ============================================================================
// MCP Server (AI assistant)
// ============================================================================

// @portal-if HAS_MCP
window.init_mcp_fragment = function () {
    // Loads config (populates the MCP fields + endpoint URL) and wires the
    // save button. MCP settings apply live (no reboot).
    initConfigFragment('mcp-save-btn', false);

    var cfgBox = document.getElementById('mcp_vscode_config');
    function fillVsCodeConfig(token) {
        if (!cfgBox) return;
        var url = 'http://' + window.location.host + '/mcp';
        cfgBox.value =
            '{\n' +
            '  "servers": {\n' +
            '    "esp32-macropad": {\n' +
            '      "type": "http",\n' +
            '      "url": "' + url + '",\n' +
            '      "headers": {\n' +
            '        "Authorization": "Bearer ' + (token || 'YOUR_TOKEN_HERE') + '"\n' +
            '      }\n' +
            '    }\n' +
            '  }\n' +
            '}';
    }
    fillVsCodeConfig();

    var cfgCopyBtn = document.getElementById('mcp-copy-config-btn');
    if (cfgCopyBtn) cfgCopyBtn.addEventListener('click', async function () {
        if (!cfgBox || !cfgBox.value) return;
        try {
            await copyTextToClipboard(cfgBox.value);
            showMessage('Configuration copied', 'success');
        } catch (e) {
            showMessage('Could not copy configuration', 'error');
        }
    });

    var mcpGenBtn = document.getElementById('mcp-generate-token-btn');
    if (mcpGenBtn) mcpGenBtn.addEventListener('click', async function () {
        if (!confirm('Generate a new MCP token? Any existing token will stop working.')) return;
        try {
            var resp = await fetch('/api/config?no_reboot=1', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ mcp_generate_token: true })
            });
            var r = await resp.json();
            if (r.success && r.mcp_token) {
                var grp = document.getElementById('mcp_token_display_group');
                var val = document.getElementById('mcp_token_value');
                var warn = document.getElementById('mcp_token_warning');
                var status = document.getElementById('mcp_token_status');
                var configWarning = document.getElementById('mcp_config_token_warning');
                if (val) val.value = r.mcp_token;
                if (grp) grp.style.display = '';
                if (warn) warn.style.display = '';
                if (status) status.textContent = 'A token is set (hidden). Generate a new one to replace it.';
                fillVsCodeConfig(r.mcp_token);
                if (configWarning) configWarning.style.display = '';
                showMessage('New MCP token generated', 'success');
            } else {
                showMessage('Failed to generate token', 'error');
            }
        } catch (e) {
            showMessage('Error generating token: ' + e.message, 'error');
        }
    });

    var mcpCopyBtn = document.getElementById('mcp-copy-token-btn');
    if (mcpCopyBtn) mcpCopyBtn.addEventListener('click', async function () {
        var val = document.getElementById('mcp_token_value');
        if (!val || !val.value) return;
        try {
            await copyTextToClipboard(val.value);
            showMessage('Token copied', 'success');
        } catch (e) {
            showMessage('Could not copy token', 'error');
        }
    });
};
// @portal-endif

// ============================================================================
// Operating Mode
// ============================================================================

// @portal-if !IS_EPAPER_FRAME
window.init_mode_fragment = function () {
    initConfigFragment('mode-save-btn', true);

    var sleepButton = document.getElementById('sleep-now-btn');
    if (sleepButton) sleepButton.addEventListener('click', async function () {
        var input = document.getElementById('sleep-seconds');
        var seconds = Number(input.value);
        if (!Number.isInteger(seconds) || seconds < 1 || seconds > 65535) {
            showMessage('Sleep duration must be an integer from 1 to 65535 seconds', 'error');
            return;
        }
        sleepButton.disabled = true;
        try {
            var response = await fetch('/api/sleep?seconds=' + seconds, { method: 'POST' });
            var result = await response.json();
            if (!response.ok || !result.success) throw new Error(result.message || 'Sleep request failed');
            input.disabled = true;
            if (typeof stopHealthPolling === 'function') stopHealthPolling();
            document.getElementById('sleep-status').textContent =
                'Device sleeping for ' + seconds + ' seconds. Close this tab when finished.';
        } catch (error) {
            showMessage('Could not put device to sleep: ' + error.message, 'error');
            sleepButton.disabled = false;
        }
    });

    // Hide the BLE option unless the firmware build advertises BLE telemetry.
    function applyCapsVisibility() {
        var caps = (window.__device_caps || {});
        var bleOpt = document.getElementById('mode_opt_duty_cycle_ble');
        if (bleOpt) bleOpt.style.display = caps.ble ? '' : 'none';
        var epOpt = document.getElementById('mode_opt_duty_cycle_epaper_frame');
        if (epOpt) epOpt.style.display = caps.epaper ? '' : 'none';
        // If BLE was the persisted choice but the build no longer supports it,
        // fall back to always_on.
        if (!caps.ble) {
            var bleRadio = document.getElementById('operating_mode_duty_cycle_ble');
            if (bleRadio && bleRadio.checked) {
                var alwaysOn = document.getElementById('operating_mode_always_on');
                if (alwaysOn) alwaysOn.checked = true;
            }
        }
        if (!caps.epaper) {
            var epRadio = document.getElementById('operating_mode_duty_cycle_epaper_frame');
            if (epRadio && epRadio.checked) {
                var alwaysOn = document.getElementById('operating_mode_always_on');
                if (alwaysOn) alwaysOn.checked = true;
            }
        }
    }

    function getSelectedMode() {
        var checked = document.querySelector('input[type="radio"][name="operating_mode"]:checked');
        return checked ? checked.value : 'always_on';
    }

    function updateModeVisibility() {
        var mode = getSelectedMode();
        var isDutyHa = (mode === 'duty_cycle_ha');
        var isDutyBle = (mode === 'duty_cycle_ble');
        var isDutyEpaper = (mode === 'duty_cycle_epaper_frame');
        var isAnyDuty = isDutyHa || isDutyBle || isDutyEpaper;

        var dc = document.getElementById('duty-cycle-settings');
        if (dc) dc.style.display = isAnyDuty ? '' : 'none';
        // Wi-Fi backoff is meaningless for BLE.
        var backoff = document.getElementById('wifi-backoff-row');
        if (backoff) backoff.style.display = (isDutyHa || isDutyEpaper) ? '' : 'none';
        var ble = document.getElementById('ble-telemetry-settings');
        if (ble) ble.style.display = isDutyBle ? '' : 'none';
    }

    var radios = document.querySelectorAll('input[type="radio"][name="operating_mode"]');
    radios.forEach(function (r) { r.addEventListener('change', updateModeVisibility); });

    // loadConfig() runs asynchronously; observe selection until the populated
    // value differs from the initial DOM state (or we time out).
    var initial = getSelectedMode();
    var attempts = 0;
    var timer = setInterval(function () {
        attempts++;
        if (getSelectedMode() !== initial || (window.__device_caps && Object.keys(window.__device_caps).length) || attempts > 40) {
            clearInterval(timer);
            applyCapsVisibility();
            updateModeVisibility();
        }
    }, 50);

    applyCapsVisibility();
    updateModeVisibility();
};

// ============================================================================
// Factory Reset
// ============================================================================

// @portal-endif
window.init_factory_reset_fragment = function () {
    var btn = document.getElementById('reset-btn');
    if (btn) btn.addEventListener('click', function () {
        if (typeof resetConfig === 'function') resetConfig();
    });
};

// ============================================================================
// Brightness
// ============================================================================

// @portal-if HAS_DISPLAY
window.init_brightness_fragment = function () {
    initConfigFragment('brightness-save-btn', false);
    var slider = document.getElementById('backlight_brightness');
    if (slider) slider.addEventListener('input', handleBrightnessChange);
    if (typeof bindingInitStaticInputs === 'function') bindingInitStaticInputs();
};

window.init_rotation_fragment = function () {
    initConfigFragment('rotation-save-btn', function (config) {
        return Number(config.display_rotation) !== Number(window.deviceConfig ? window.deviceConfig.display_rotation : 0);
    });
};

// ============================================================================
// Screen Preview
// ============================================================================

window.init_screen_preview_fragment = function () {
    var frame = document.getElementById('screen-preview-frame');
    var image = document.getElementById('screen-preview-image');
    var placeholder = document.getElementById('screen-preview-placeholder');
    var captureButton = document.getElementById('screen-preview-capture-btn');
    var captureLabel = document.getElementById('screen-preview-capture-label');
    var spinner = document.getElementById('screen-preview-spinner');
    var status = document.getElementById('screen-preview-status');
    var screenSelect = document.getElementById('screen_preview_selection');
    var touchSupported = false;
    var captured = false;
    var tapInFlight = false;
    var screenSyncInFlight = false;
    var screenChangeInFlight = false;
    var screenSyncTimer = 0;

    if (!frame || !image || !captureButton) return;

    function setPreviewInteractive(enabled) {
        frame.classList.toggle('screen-preview-interactive', enabled);
    }

    function invalidatePreview() {
        captured = false;
        setPreviewInteractive(false);
        image.onload = null;
        image.onerror = null;
        image.style.display = 'none';
        if (placeholder) placeholder.style.display = '';
    }

    function capturePreview(afterTap) {
        captureButton.disabled = true;
        if (spinner) spinner.style.display = '';
        if (status) status.textContent = afterTap ? 'Refreshing preview...' : 'Capturing preview...';

        image.onload = function () {
            if (!image.isConnected) return;
            captured = true;
            image.style.display = '';
            if (placeholder) placeholder.style.display = 'none';
            setPreviewInteractive(touchSupported);
            frame.classList.remove('screen-preview-busy');
            tapInFlight = false;
            captureButton.disabled = false;
            if (spinner) spinner.style.display = 'none';
            if (captureLabel) captureLabel.textContent = 'Refresh Preview';
            if (status) status.textContent = afterTap
                ? 'Tap queued. Preview refreshed at ' + new Date().toLocaleTimeString() + '.'
                : 'Preview captured at ' + new Date().toLocaleTimeString() + '.';
        };
        image.onerror = function () {
            if (!image.isConnected) return;
            captured = false;
            setPreviewInteractive(false);
            frame.classList.remove('screen-preview-busy');
            tapInFlight = false;
            captureButton.disabled = false;
            if (spinner) spinner.style.display = 'none';
            if (status) status.textContent = afterTap
                ? 'Tap was queued, but preview refresh failed. Try again.'
                : 'Preview capture failed. Try again.';
        };
        image.src = '/api/screenshot?_=' + Date.now();
    }

    async function syncCurrentScreen() {
        if (!screenSelect || !screenSelect.isConnected) {
            clearInterval(screenSyncTimer);
            return;
        }
        if (screenSyncInFlight || screenChangeInFlight) return;
        screenSyncInFlight = true;
        try {
            var info = await getDeviceInfo(true);
            if (!info || !screenSelect.isConnected || !info.current_screen) return;
            if (screenSelect.value !== info.current_screen) {
                screenSelect.value = info.current_screen;
                screenSelect.dataset.currentScreen = info.current_screen;
            }
        } finally {
            screenSyncInFlight = false;
        }
    }

    getDeviceInfo().then(function (info) {
        if (!info || !frame.isConnected) return;

        touchSupported = info.has_touch === true;

        var width = Number(info.display_coord_width);
        var height = Number(info.display_coord_height);
        if (width > 0 && height > 0) {
            frame.style.setProperty('--screen-preview-ratio', width + ' / ' + height);
            frame.classList.toggle('screen-preview-frame-portrait', height > width);
        }

        var screens = info.available_screens;
        var group = document.getElementById('screen-preview-selection-group');
        if (group && screenSelect && screens && screens.length > 0) {
            group.style.display = '';
            screenSelect.innerHTML = '';
            screens.forEach(function (screen) {
                var opt = document.createElement('option');
                opt.value = screen.id;
                opt.textContent = screen.name;
                opt.selected = screen.id === info.current_screen;
                screenSelect.appendChild(opt);
            });
            screenSelect.dataset.currentScreen = info.current_screen || screenSelect.value;
            capturePreview(false);
        }
    });

    if (screenSelect) {
        screenSelect.addEventListener('change', async function (event) {
            var previousScreen = screenSelect.dataset.currentScreen || '';
            invalidatePreview();
            captureButton.disabled = true;
            if (status) status.textContent = 'Switching screen...';
            screenChangeInFlight = true;
            var changed = await handleScreenChange(event);
            screenChangeInFlight = false;
            if (!captureButton.isConnected) return;
            captureButton.disabled = false;
            if (changed) {
                screenSelect.dataset.currentScreen = screenSelect.value;
                capturePreview(false);
            } else {
                screenSelect.value = previousScreen;
                if (status) status.textContent = 'Screen change failed. The previous screen remains active.';
            }
        });
    }

    captureButton.addEventListener('click', function () {
        capturePreview(false);
    });

    screenSyncTimer = setInterval(syncCurrentScreen, 2000);

    image.addEventListener('click', async function (event) {
        if (!touchSupported || !captured || tapInFlight) return;
        var rect = image.getBoundingClientRect();
        var naturalWidth = image.naturalWidth;
        var naturalHeight = image.naturalHeight;
        if (!naturalWidth || !naturalHeight || !rect.width || !rect.height) return;

        var scale = Math.min(rect.width / naturalWidth, rect.height / naturalHeight);
        var renderedWidth = naturalWidth * scale;
        var renderedHeight = naturalHeight * scale;
        var offsetX = (rect.width - renderedWidth) / 2;
        var offsetY = (rect.height - renderedHeight) / 2;
        var imageX = event.clientX - rect.left - offsetX;
        var imageY = event.clientY - rect.top - offsetY;
        if (imageX < 0 || imageY < 0 || imageX >= renderedWidth || imageY >= renderedHeight) return;

        var x = Math.min(naturalWidth - 1, Math.floor(imageX / scale));
        var y = Math.min(naturalHeight - 1, Math.floor(imageY / scale));
        tapInFlight = true;
        captureButton.disabled = true;
        setPreviewInteractive(false);
        frame.classList.add('screen-preview-busy');
        if (status) status.textContent = 'Queueing tap...';

        try {
            var response = await fetch('/api/screen/tap?x=' + x + '&y=' + y, { method: 'POST' });
            var body = null;
            try { body = await response.json(); } catch (_) {}
            if (response.status !== 202) {
                throw new Error((body && body.message) || ('HTTP ' + response.status));
            }
            if (status) status.textContent = 'Tap queued. Refreshing preview...';
            setTimeout(function () { capturePreview(true); }, 500);
        } catch (error) {
            tapInFlight = false;
            frame.classList.remove('screen-preview-busy');
            setPreviewInteractive(touchSupported && captured);
            captureButton.disabled = false;
            if (status) status.textContent = 'Tap failed: ' + error.message;
        }
    });
};

// ============================================================================
// Screen Saver
// ============================================================================

// @portal-if !SCREENSAVER_BACKLIGHT_ONLY
window.init_screensaver_fragment = async function () {
    var saveButton = document.getElementById('screensaver-save-btn');
    var info = await getDeviceInfo();
    if (saveButton !== document.getElementById('screensaver-save-btn')) return;
    var idlePad = document.getElementById('idle_screen_pad');
    if (idlePad && info && info.available_screens) {
        info.available_screens.forEach(function (screen) {
            if (screen.id.indexOf('pad_') !== 0) return;
            var option = document.createElement('option');
            option.value = screen.id;
            option.textContent = screen.name;
            idlePad.appendChild(option);
        });
    }
    initConfigFragment('screensaver-save-btn', false);
    window.screensaverTimelineUpdate = function () {
        var idleEnabled = document.getElementById('idle_screen_enabled');
        var idleTimeout = document.getElementById('idle_screen_timeout_seconds');
        var idlePadSelect = document.getElementById('idle_screen_pad');
        var sleepEnabled = document.getElementById('screen_saver_enabled');
        var sleepTimeout = document.getElementById('screen_saver_timeout_seconds');
        var idleStep = document.getElementById('screensaver-timeline-idle');
        var sleepStep = document.getElementById('screensaver-timeline-sleep');
        var rail = document.getElementById('screensaver-timeline-rail');
        var idleTime = document.getElementById('screensaver-timeline-idle-time');
        var sleepTime = document.getElementById('screensaver-timeline-sleep-time');
        var idleTitle = document.getElementById('screensaver-timeline-idle-title');
        var summary = document.getElementById('screensaver-timeline-summary');
        if (!idleEnabled || !idleTimeout || !idlePadSelect || !sleepEnabled || !sleepTimeout ||
            !idleStep || !sleepStep || !rail || !idleTime || !sleepTime || !idleTitle || !summary) return;

        var formatDuration = function (seconds) {
            if (seconds < 60) return seconds + ' sec';
            if (seconds % 60 === 0) return (seconds / 60) + ' min';
            return Math.floor(seconds / 60) + ' min ' + (seconds % 60) + ' sec';
        };
        var idleSeconds = Number(idleTimeout.value) || 0;
        var sleepSeconds = Number(sleepTimeout.value) || 0;
        var settings = document.getElementById('screensaver-sleep-settings');
        var keepPanelAwake = settings && settings.dataset.keepPanelAwake === 'true';
        var hasIdle = idleEnabled.checked && idleSeconds > 0 && idlePadSelect.value;
        var hasSleep = sleepEnabled.checked && sleepSeconds > 0;
        var idleName = idlePadSelect.options[idlePadSelect.selectedIndex];

        idleStep.hidden = !hasIdle;
        sleepStep.hidden = !hasSleep;
        rail.dataset.stageCount = (hasIdle ? 1 : 0) + (hasSleep ? 1 : 0);
        if (hasIdle) {
            idleTime.textContent = formatDuration(idleSeconds);
            idleTitle.textContent = idleName ? idleName.textContent : 'Idle screen';
        }
        if (hasSleep) sleepTime.textContent = formatDuration(sleepSeconds);

        if (!hasIdle && !hasSleep) {
            summary.textContent = 'The current screen stays visible until activity.';
        } else if (hasIdle && hasSleep) {
            summary.textContent = keepPanelAwake ? 'The idle screen appears first, then the backlight fades off.' : 'The idle screen appears first, then the display turns off.';
        } else if (hasIdle) {
            summary.textContent = 'The idle screen remains visible until activity.';
        } else {
            summary.textContent = keepPanelAwake ? 'The backlight fades off after the selected delay; the display controller stays active.' : 'The display turns off after the selected delay.';
        }
    };
    ['idle_screen_enabled', 'idle_screen_timeout_seconds', 'idle_screen_pad',
        'screen_saver_enabled', 'screen_saver_timeout_seconds'].forEach(function (id) {
        var field = document.getElementById(id);
        if (field) field.addEventListener('input', window.screensaverTimelineUpdate);
        if (field) field.addEventListener('change', window.screensaverTimelineUpdate);
    });
    window.screensaverTimelineUpdate();
    // Initialize binding validator on inputs
    if (typeof bindingInitStaticInputs === 'function') bindingInitStaticInputs();
};
// @portal-endif

// ============================================================================
// Swipe Actions
// ============================================================================

window.init_swipe_actions_fragment = async function () {
    if (typeof swipeInitEditors === 'function') await swipeInitEditors();
    if (typeof loadSwipeActions === 'function') await loadSwipeActions();
    actionEditorWireFragment(SWIPE_DIRECTIONS);
};

// ============================================================================
// Boot Actions
// ============================================================================

window.init_boot_actions_fragment = async function () {
    if (typeof bootActionsInitEditors === 'function') await bootActionsInitEditors();
    if (typeof loadBootActions === 'function') await loadBootActions();
    actionEditorWireFragment(BOOT_ACTION_PREFIXES);
};

window.init_system_screens_fragment = async function () {
    await bootAppearanceInit();
};
// @portal-endif

// ============================================================================
// Hardware Buttons
// ============================================================================

// @portal-if HAS_BUTTON
window.init_hw_buttons_fragment = function () {
    if (typeof initHwButtons === 'function') initHwButtons();
};
// @portal-endif

// ============================================================================
// Timers
// ============================================================================

// @portal-if HAS_DISPLAY
window.init_timers_fragment = async function () {
    if (typeof timerConfigInitEditors === 'function') await timerConfigInitEditors();
    if (typeof loadTimerConfig === 'function') loadTimerConfig();
    actionEditorWireFragment(TIMER_EXPIRE_PREFIXES);
};
// @portal-endif

// ============================================================================
// Keyboard
// ============================================================================

// @portal-if HAS_BLE_HID || HAS_USB_HID
window.init_hid_fragment = function () {
    initConfigFragment('hid-save-btn', true);
};
// @portal-endif

// ============================================================================
// Home Assistant
// ============================================================================

// @portal-if HAS_HOME_ASSISTANT
function updateHaApiSettings(config) {
    if (typeof config.ha_api_status !== 'string') return;
    if (document.getElementById('ha-connection-root')) {
        var key = document.getElementById('ha_api_key');
        key.type = 'password';
        key.value = '';
        key.dataset.draft = '';
        key.placeholder = config.ha_api_key_set ? 'Saved on device' : 'No key set';
        document.getElementById('ha_api_key_status').textContent = config.ha_api_key_set ?
            'Ready to copy into Home Assistant.' : 'Home Assistant sets the key when you add this device.';
        document.getElementById('ha-api-save-btn').hidden = true;
        document.getElementById('ha-api-reveal').textContent = 'Reveal';
        haUpdatePairing(config);
        return;
    }
    // @portal-if HAS_HA_VOICE
    var voiceStatus = document.getElementById('ha-satellite-active');
    if (voiceStatus) voiceStatus.textContent = config.ha_satellite_status || '';
    // @portal-if HAS_SOUND_PLAYER
    if (document.getElementById('ha-voice-save-btn')) {
        document.getElementById('ha_satellite_allow_start_conversation').checked =
            config.ha_satellite_allow_start_conversation !== false;
    }
    // @portal-endif
    // @portal-endif
}

function validateHaApiKey(config) {
    var key = config.ha_api_key.trim();
    config.ha_api_key = key;
    if (!/^[A-Za-z0-9+/]{42}[AEIMQUYcgkosw048]=$/.test(key)) {
        return { valid: false, message: 'The encryption key must be 32 bytes in base64 (44 characters ending in =).' };
    }
    return { valid: true };
}
// @portal-endif

// @portal-if HAS_HOME_ASSISTANT
function normalizeHaUrl(value) {
    var input = typeof value === 'string' ? value.trim() : '';
    if (!input) return { valid: true, value: '' };
    try {
        var url = new URL(input);
        if ((url.protocol !== 'http:' && url.protocol !== 'https:') ||
                !url.hostname || url.username || url.password || url.search || url.hash) {
            throw new Error('Unsupported Home Assistant URL');
        }
        var normalized = url.href.replace(/\/+$/, '');
        if (normalized.length >= 128) {
            return { valid: false, message: 'Home Assistant URL must be shorter than 128 characters.' };
        }
        return { valid: true, value: normalized };
    } catch (error) {
        return {
            valid: false,
            message: 'Enter a full http:// or https:// URL without credentials, query parameters, or a fragment.'
        };
    }
}

function validateHaUrl(config) {
    var result = normalizeHaUrl(config.ha_url);
    if (!result.valid) return { valid: false, message: result.message };
    config.ha_url = result.value;
    return { valid: true };
}

function haTokenClientName(deviceName, state) {
    var name = 'ESP32 Macropad' + (deviceName ? ' (' + deviceName + ')' : '');
    return name + ' ' + new Date(Date.now()).toISOString().replace(/[:.]/g, '-') +
        ' ' + state.slice(0, 12);
}

async function haExchangeAuthCode(record, code) {
    var body = new FormData();
    body.append('grant_type', 'authorization_code');
    body.append('code', code);
    body.append('client_id', record.clientId);
    var response = await fetch(record.hassUrl.replace(/\/+$/, '') + '/auth/token', {
        method: 'POST',
        credentials: 'same-origin',
        body: body
    });
    if (!response.ok) throw new Error('Unable to exchange the Home Assistant authorization code.');
    var tokens = await response.json();
    if (!tokens || typeof tokens.access_token !== 'string' || !tokens.access_token) {
        throw new Error('Home Assistant returned an invalid sign-in response.');
    }
    tokens.hassUrl = record.hassUrl;
    tokens.clientId = record.clientId;
    return { data: tokens };
}

function haRequestLongLivedToken(auth, deviceName, state, onAuthenticated) {
    return new Promise(function (resolve, reject) {
        if (!auth || !auth.data || typeof auth.data.access_token !== 'string' ||
                !auth.data.access_token) {
            reject(new Error('Home Assistant sign-in did not provide an access token.'));
            return;
        }

        var socket = null;
        var settled = false;
        var authenticated = false;
        var authSent = false;
        var timeout = setTimeout(function () {
            finish(new Error('Home Assistant WebSocket request timed out.'));
        }, 15000);

        function finish(error, result) {
            if (settled) return;
            settled = true;
            clearTimeout(timeout);
            if (socket) {
                socket.removeEventListener('message', onMessage);
                socket.removeEventListener('error', onError);
                socket.removeEventListener('close', onClose);
                socket.close();
            }
            if (error) reject(error);
            else resolve(result);
        }

        function send(message) {
            try {
                socket.send(JSON.stringify(message));
                return true;
            } catch (error) {
                finish(new Error('Could not send a request to the Home Assistant WebSocket API.'));
                return false;
            }
        }

        function onMessage(event) {
            var message;
            try {
                message = JSON.parse(event.data);
            } catch (error) {
                finish(new Error('Home Assistant returned an invalid WebSocket response.'));
                return;
            }
            if (message.type === 'auth_required') {
                if (authSent) {
                    finish(new Error('Home Assistant requested authorization more than once.'));
                    return;
                }
                authSent = true;
                send({
                    type: 'auth',
                    access_token: auth.data.access_token
                });
            } else if (message.type === 'auth_invalid') {
                finish(new Error('Home Assistant rejected the temporary authorization.'));
            } else if (message.type === 'auth_ok') {
                if (!authSent || authenticated) return;
                authenticated = true;
                if (onAuthenticated) onAuthenticated();
                send({
                    id: 1,
                    type: 'auth/long_lived_access_token',
                    client_name: haTokenClientName(deviceName, state),
                    lifespan: 3650
                });
            } else if (message.type === 'result' && message.id === 1) {
                if (!authenticated) {
                    finish(new Error('Home Assistant returned a token response before authorization.'));
                } else if (!message.success) {
                    var detail = message.error &&
                        (message.error.message || message.error.code);
                    finish(new Error(typeof detail === 'string'
                        ? detail
                        : 'Home Assistant rejected the token request.'));
                } else {
                    finish(null, message.result);
                }
            }
        }

        function onError() {
            finish(new Error('Could not connect to the Home Assistant WebSocket API.'));
        }

        function onClose() {
            finish(new Error('Home Assistant closed the WebSocket before completing the request.'));
        }

        try {
            var url = new URL(auth.data.hassUrl);
            url.protocol = url.protocol === 'https:' ? 'wss:' : 'ws:';
            url.pathname = url.pathname.replace(/\/+$/, '') + '/api/websocket';
            url.search = '';
            url.hash = '';
            socket = new WebSocket(url.href);
            socket.addEventListener('message', onMessage);
            socket.addEventListener('error', onError);
            socket.addEventListener('close', onClose);
        } catch (error) {
            finish(new Error('Could not open the Home Assistant WebSocket API.'));
        }
    });
}

function haOAuthRedirectUrl() {
    var redirect = new URL(window.location.pathname, window.location.origin);
    redirect.searchParams.set('ha_signin', '1');
    return redirect.href;
}

function consumeHaOAuthState(state) {
    if (typeof state !== 'string' || !/^[a-f0-9]{64}$/.test(state)) {
        throw new Error('The Home Assistant sign-in response is invalid or expired.');
    }
    var key = 'ha-oauth-' + state;
    var stored = sessionStorage.getItem(key);
    sessionStorage.removeItem(key);
    if (!stored) throw new Error('The Home Assistant sign-in response is invalid or expired.');
    var record = JSON.parse(stored);
    var age = Date.now() - record.createdAt;
    var normalized = normalizeHaUrl(record.hassUrl);
    if (record.state !== state || record.clientId !== window.location.origin + '/' ||
            record.redirectUrl !== haOAuthRedirectUrl() || age < 0 || age > 600000 ||
            !normalized.valid || normalized.value !== record.hassUrl) {
        throw new Error('The Home Assistant sign-in response is invalid or expired.');
    }
    return record;
}

function haUpdateExternalLinks(root, config) {
    var field = root.id === 'ha-overview-root' ? null : root.querySelector('#ha_url');
    var value = field ? field.value.trim() : config.ha_url;
    var base = null;
    var normalized = normalizeHaUrl(value);
    var invalid = !normalized.valid;
    if (!invalid && normalized.value) base = new URL(normalized.value);
    if (field) {
        if (invalid) field.setAttribute('aria-invalid', 'true');
        else field.removeAttribute('aria-invalid');
        root.querySelector('#ha-url-help').textContent = invalid ?
            normalized.message :
            'Include http:// or https:// and the port, if needed.';
    } else if (invalid) {
        console.warn('Cannot open configured Home Assistant URL:', normalized.message);
    }
    [
        ['[data-ha-integrations]', '/config/integrations/dashboard', 'integrations'],
        ['[data-ha-security]', '/profile/security', 'profile_security']
    ].forEach(function (entry) {
        var href = 'https://my.home-assistant.io/redirect/' + entry[2];
        if (base) {
            var url = new URL(base.href);
            url.pathname = url.pathname.replace(/\/$/, '') + entry[1];
            url.search = '';
            url.hash = '';
            href = url.href;
        }
        root.querySelectorAll(entry[0]).forEach(function (link) { link.href = href; });
    });
}

function haUpdatePairing(config) {
    var hasKey = config.ha_api_key_set === true;
    var keySetup = document.getElementById('ha-key-setup');
    keySetup.hidden = false;
    var keyState = hasKey ? 'paired' : 'unpaired';
    if (keySetup.dataset.keyState !== keyState) {
        keySetup.open = hasKey;
        keySetup.dataset.keyState = keyState;
    }
    document.getElementById('ha-key-setup-summary').hidden = hasKey;
    document.getElementById('ha-manual-key-instructions').hidden = hasKey;
    document.getElementById('ha-pairing-instructions').hidden = hasKey;
    document.getElementById('ha-api-reveal').hidden = !hasKey;
    document.getElementById('ha-api-copy').hidden = !hasKey;
    document.getElementById('ha-api-generate').hidden = hasKey;
    document.getElementById('ha-api-reset').hidden = !hasKey;
    var root = document.getElementById('ha-connection-root');
    haUpdateApiStatus(root, config);
    haUpdateExternalLinks(root, config);
}

function haServerFeatures() {
    var features = [];
    // @portal-if HAS_HOME_ASSISTANT && HAS_DISPLAY
    features.push('entity search');
    // @portal-endif
    // @portal-if HAS_HA_HISTORY
    features.push('chart history');
    // @portal-endif
    // @portal-if HAS_HA_VOICE && HAS_SOUND_PLAYER
    features.push('spoken voice replies');
    // @portal-endif
    return features;
}

function haNativeFeatures() {
    var features = ['device sensors and controls'];
    // @portal-if HAS_DISPLAY || HAS_BUTTON
    features.push('button actions');
    // @portal-endif
    // @portal-if HAS_HOME_ASSISTANT && HAS_DISPLAY
    features.push('live entity values');
    // @portal-endif
    // @portal-if HAS_HA_VOICE && HAS_SOUND_PLAYER
    features.push('satellite voice');
    // @portal-endif
    // @portal-if HAS_HA_VOICE && !HAS_SOUND_PLAYER
    features.push('text-only voice satellite');
    // @portal-endif
    // @portal-if HAS_CAMERA
    features.push('camera presence and snapshot controls');
    // @portal-endif
    // @portal-if HAS_HA_MEDIA_PLAYER
    features.push('speaker playback');
    // @portal-endif
    return features;
}

function haUpdateApiStatus(root, config) {
    var configured = config.ha_url && (!haServerFeatures().length || config.ha_token_set === true);
    var status = root.querySelector('[data-ha-api-status]');
    status.textContent = configured ? 'Configured' : 'Not configured';
    status.parentElement.querySelector('.status-dot').className = 'status-dot ' + (configured ? 'connected' : 'warning');
    var signInButton = root.querySelector('#ha-signin-btn');
    if (signInButton) {
        signInButton.textContent = config.ha_token_set === true
            ? 'Sign in and replace device token'
            : 'Sign in and create token automatically';
    }
}

function haPollStatus(root, target, onConfig, initialConfig, onError, shouldShowReboot) {
    var stopped = false;
    var timer;
    var controller;
    function showStatus(text, indicator) {
        target.textContent = text;
        target.parentElement.querySelector('.status-dot').className = 'status-dot ' + indicator;
    }
    function dispose() {
        stopped = true;
        clearTimeout(timer);
        if (controller) controller.abort();
        window.removeEventListener('portal-fragment-leave', dispose);
        window.removeEventListener('focus', refresh);
    }
    function refresh() {
        if (stopped || controller) return;
        clearTimeout(timer);
        poll();
    }
    async function poll() {
        if (stopped || !root.isConnected) return;
        controller = new AbortController();
        var deadline = setTimeout(function () { controller.abort(); }, 8000);
        try {
            var config = initialConfig;
            initialConfig = null;
            if (!config) {
                var response = await fetch('/api/config', { signal: controller.signal, cache: 'no-store' });
                if (!response.ok) throw new Error('Status request failed');
                config = await response.json();
            }
            if (stopped || !root.isConnected) return;
            var status = config.ha_api_status;
            if (status === 'Connected to Home Assistant.') {
                showStatus('Connected', 'connected');
            } else if (status === 'Waiting for Home Assistant. Add this device in the ESPHome integration.') {
                showStatus('Waiting for Home Assistant', 'warning');
            } else if (status === 'Ready to add in Home Assistant.') {
                showStatus(config.ha_api_key_set === true ?
                    'Restart required' : 'Ready to add in Home Assistant.', 'unconfigured');
                if (config.ha_api_key_set === true && typeof pendingRebootFlag !== 'undefined' && !pendingRebootFlag &&
                        (!shouldShowReboot || shouldShowReboot())) {
                    setPendingReboot();
                }
            } else {
                showStatus(typeof status === 'string' && status ? status : 'Status unavailable', 'unconfigured');
            }
            if (onConfig) onConfig(config);
        } catch (error) {
            if (!stopped && root.isConnected) {
                showStatus('Status unavailable', 'unconfigured');
                var apiStatus = root.querySelector('[data-ha-api-status]');
                if (apiStatus) {
                    apiStatus.textContent = 'Settings unavailable';
                    apiStatus.parentElement.querySelector('.status-dot').className = 'status-dot unconfigured';
                }
                if (onError) onError();
            }
        } finally {
            clearTimeout(deadline);
            controller = null;
            if (!stopped && root.isConnected) timer = setTimeout(poll, 5000);
        }
    }
    window.addEventListener('portal-fragment-leave', dispose);
    window.addEventListener('focus', refresh);
    poll();
}

window.init_ha_overview_fragment = function () {
    var root = document.getElementById('ha-overview-root');
    var steps = root.querySelector('.ha-setup-steps');
    var status = document.getElementById('ha-setup-status');
    var retry = document.getElementById('ha-setup-retry');
    var polling = false;
    var complete = false;
    var pairing = false;
    var pairingStarted = false;
    var timer;
    var reconnect;
    function updateSteps(current) {
        steps.querySelectorAll('li').forEach(function (step, index) {
            var completed = index < current || current === 2;
            var active = index === current && !completed;
            step.classList.toggle('is-complete', completed);
            step.classList.toggle('is-current', active);
            step.querySelector('.ha-setup-step-marker').textContent = completed ? '\u2713' : String(index + 1);
            step.querySelector('[data-ha-step-state]').textContent = completed ?
                ' (completed)' : active ? ' (current step)' : '';
            if (active) step.setAttribute('aria-current', 'step');
            else step.removeAttribute('aria-current');
        });
    }
    function stopPairing() {
        pairing = false;
        clearTimeout(timer);
        if (reconnect) {
            reconnect.resolve();
            reconnect = null;
        }
    }
    function startPairing() {
        stopPairing();
        pairing = true;
        pairingStarted = true;
        retry.hidden = true;
        status.hidden = true;
        status.textContent = '';
        timer = setTimeout(function () {
            pairing = false;
            retry.hidden = false;
            status.hidden = false;
            status.textContent = 'Home Assistant has not connected. Check that the device is powered on and finish adding it in Devices & services.';
            if (reconnect) {
                reconnect.reject(new Error('Could not reconnect. Check that your device is powered on and connected to Wi-Fi, then try again.'));
                reconnect = null;
            }
        }, 120000);
    }
    function update(config) {
        if (!root.isConnected) return;
        var accessSaved = !window.__haPendingSignIn && !!config.ha_url &&
            (!haServerFeatures().length || config.ha_token_set === true);
        var connected = config.ha_api_status === 'Connected to Home Assistant.';
        var deviceName = config.device_name || 'Your device';
        if (reconnect) {
            reconnect.resolve();
            reconnect = null;
            status.hidden = false;
            status.textContent = 'Your device is back online. Waiting for Home Assistant...';
        }
        complete = accessSaved && (complete || connected);
        if (complete) {
            stopPairing();
            pairingStarted = false;
        }
        document.getElementById('ha-setup-signin').hidden = accessSaved;
        document.getElementById('ha-setup-pairing').hidden = !accessSaved || complete;
        document.getElementById('ha-setup-complete').hidden = !complete;
        updateSteps(complete ? 2 : accessSaved ? 1 : 0);
        document.getElementById('ha-setup-device-name').textContent = deviceName;
        document.getElementById('ha-setup-success-icon').hidden = !connected;
        document.getElementById('ha-setup-complete-title').textContent = connected ?
            'This device is connected to Home Assistant.' : 'Home Assistant';
        document.getElementById('ha-overview-status').parentElement.hidden = connected;
        document.getElementById('ha-overview-status').textContent = connected ?
            deviceName + ' is connected.' : 'Disconnected. Waiting for Home Assistant...';
        haUpdateExternalLinks(root, config);
    }
    function unavailable() {
        document.getElementById('ha-setup-success-icon').hidden = true;
        document.getElementById('ha-setup-complete-title').textContent = 'Home Assistant';
        document.getElementById('ha-overview-status').textContent = 'Device unavailable. Waiting for it to reconnect...';
        document.getElementById('ha-overview-status').parentElement.hidden = false;
        if (!pairing || reconnect || portalOperation.active) return;
        portalOperation.run({ title: 'Reconnecting to your device', steps: steps }, function (operation) {
            operation.stage('Waiting for your device to reconnect. This page will update automatically.');
            return new Promise(function (resolve, reject) { reconnect = { resolve: resolve, reject: reject }; });
        }).catch(function (error) {
            stopPairing();
            status.hidden = false;
            status.textContent = 'Could not show reconnection progress. Please try again.';
            retry.hidden = false;
            console.warn('Home Assistant reconnection dialog failed:', error);
        });
    }
    document.getElementById('ha-setup-open').addEventListener('click', startPairing);
    retry.addEventListener('click', startPairing);
    function dispose() {
        stopPairing();
        window.removeEventListener('portal-fragment-leave', dispose);
    }
    window.addEventListener('portal-fragment-leave', dispose);
    haInitServerSettings(root, function (config) {
        update(config);
        if (!polling) {
            polling = true;
            haPollStatus(root, document.getElementById('ha-overview-status'), update, config, unavailable,
                function () { return !pairingStarted; });
        }
    });
};

function haInitServerSettings(root, onConfig) {
    var guided = root.id === 'ha-overview-root';
    var usesToken = haServerFeatures().length > 0;
    var haUrlField = document.getElementById('ha_url');
    var haTokenField = document.getElementById('ha_token');
    var signInButton = document.getElementById('ha-signin-btn');
    var retrySignInButton = document.getElementById('ha-signin-retry-btn');
    var signInStatus = document.getElementById('ha-signin-status');
    var pendingHaSignIn = window.__haPendingSignIn || null;

    function setSignInStatus(message, isError) {
        signInStatus.textContent = message;
        signInStatus.classList.toggle('text-danger', !!isError);
        signInStatus.classList.toggle('text-muted', !isError);
    }

    function refreshHaTokenStatus() {
        if (guided) return;
        updateWriteOnlySecretField(
            'ha_token',
            'ha_token_status',
            window.deviceConfig && window.deviceConfig.ha_token_set === true,
            '',
            'token',
            true
        );
    }

    function updatePendingHaSignIn() {
        var pending = !!pendingHaSignIn;
        signInButton.disabled = pending;
        if (guided) signInButton.hidden = pending;
        retrySignInButton.hidden = !pending;
        haUrlField.readOnly = pending;
        haTokenField.readOnly = pending;
        if (pending) {
            haUrlField.value = pendingHaSignIn.url;
            haTokenField.value = pendingHaSignIn.token;
            setSignInStatus(guided ? 'We could not save the connection. Keep this page open and try again.' :
                'A token was created but not saved. Retry the save without signing in again.', true);
            var tokenStatus = document.getElementById('ha_token_status');
            if (tokenStatus) tokenStatus.textContent = 'A new token is waiting to be saved to this device.';
        }
    }

    function clearHaAuth(auth) {
        if (!auth || !auth.data) return;
        auth.data.access_token = '';
        auth.data.refresh_token = '';
    }

    async function revokeTemporaryHaAuth(auth) {
        if (!auth || !auth.data || !auth.data.refresh_token) {
            throw new Error('Temporary Home Assistant authorization is unavailable.');
        }
        var body = new FormData();
        body.append('token', auth.data.refresh_token);
        var response = await fetch(auth.data.hassUrl.replace(/\/+$/, '') + '/auth/revoke', {
            method: 'POST',
            credentials: 'same-origin',
            body: body
        });
        if (!response.ok) throw new Error('Home Assistant did not confirm authorization cleanup.');
    }

    async function finishPendingHaSignIn(operation, progressSteps) {
        if (!pendingHaSignIn || haUrlField.value !== pendingHaSignIn.url ||
                haTokenField.value !== pendingHaSignIn.token) return;
        var completed = pendingHaSignIn;
        pendingHaSignIn = null;
        window.__haPendingSignIn = null;
        haTokenField.value = '';
        updatePendingHaSignIn();
        if (!guided) haUpdateApiStatus(root, window.deviceConfig || {});
        haUpdateExternalLinks(root, window.deviceConfig || {});
        if (operation) operation.stage(guided ? 'Finishing connection setup...' :
            'Removing temporary sign-in authorization', progressSteps - 1, guided ? 0 : progressSteps);
        var cleanupFailed = false;
        try {
            await revokeTemporaryHaAuth(completed.auth);
        } catch (error) {
            cleanupFailed = true;
        } finally {
            clearHaAuth(completed.auth);
        }
        if (operation) operation.stage(guided ? 'Connection saved' : 'Token saved to this device',
            progressSteps, guided ? 0 : progressSteps);
        setSignInStatus(cleanupFailed
            ? guided ? 'Connection saved, but sign-in cleanup failed. Remove the temporary sign-in authorization from your Home Assistant profile.' :
                'Token saved to this device, but the temporary sign-in authorization could not be revoked. Remove it from your Home Assistant profile.'
            : guided ? '' : 'Token saved to this device. Older Home Assistant tokens are not removed automatically.',
            cleanupFailed);
        if (guided && cleanupFailed) showMessage(signInStatus.textContent, 'error');
    }

    async function saveHaApiSettings(operation, progressSteps) {
        if (operation) {
            var completedSteps = progressSteps === 2 ? 0 : 2;
            operation.stage(guided ? 'Saving connection to your device...' : 'Saving token to this device',
                completedSteps, guided ? 0 : progressSteps);
        }
        var saved = await saveFragmentConfig(false, usesToken ? ['ha_url', 'ha_token'] : ['ha_url'], validateHaUrl);
        if (!saved) {
            if (pendingHaSignIn) {
                retrySignInButton.hidden = false;
                setSignInStatus(guided ? 'We could not save the connection. Keep this page open and try again.' :
                    'The Home Assistant token was created but could not be saved to this device. Retry before leaving or reloading; reloading loses the token.', true);
            }
            return false;
        }
        if (root.isConnected) {
            if (!guided) haUpdateApiStatus(root, window.deviceConfig);
            haUpdateExternalLinks(root, window.deviceConfig);
        }
        await finishPendingHaSignIn(operation, progressSteps || 4);
        refreshHaTokenStatus();
        if (root.isConnected) onConfig(window.deviceConfig);
        return true;
    }

    function createHaOAuthState() {
        var bytes = new Uint8Array(32);
        crypto.getRandomValues(bytes);
        return Array.from(bytes, function (byte) {
            return byte.toString(16).padStart(2, '0');
        }).join('');
    }

    async function beginHaSignIn() {
        if (pendingHaSignIn) return;
        var normalized = normalizeHaUrl(haUrlField.value);
        if (!normalized.valid || !normalized.value) {
            setSignInStatus(normalized.message || 'Enter the Home Assistant URL before signing in.', true);
            return;
        }
        try {
            var state = createHaOAuthState();
            var clientId = window.location.origin + '/';
            var redirectUrl = haOAuthRedirectUrl();
            var record = {
                state: state,
                hassUrl: normalized.value,
                clientId: clientId,
                redirectUrl: redirectUrl,
                createdAt: Date.now()
            };
            sessionStorage.setItem('ha-oauth-' + state, JSON.stringify(record));
            var authorizeUrl = new URL(normalized.value.replace(/\/+$/, '') + '/auth/authorize');
            authorizeUrl.searchParams.set('response_type', 'code');
            authorizeUrl.searchParams.set('client_id', clientId);
            authorizeUrl.searchParams.set('redirect_uri', redirectUrl);
            authorizeUrl.searchParams.set('state', state);
            haUrlField.value = normalized.value;
            signInButton.disabled = true;
            haUrlField.readOnly = true;
            root.querySelectorAll('#ha-server-save-btn, #ha-url-save-btn').forEach(function (button) { button.disabled = true; });
            setSignInStatus('Opening Home Assistant sign-in...', false);
            window.location.assign(authorizeUrl.href);
        } catch (error) {
            signInButton.disabled = false;
            haUrlField.readOnly = false;
            root.querySelectorAll('#ha-server-save-btn, #ha-url-save-btn').forEach(function (button) { button.disabled = false; });
            setSignInStatus('Could not start Home Assistant sign-in. Check browser support and try again.', true);
        }
    }

    async function completeHaSignIn(callback) {
        if (portalOperation.active) {
            signInButton.disabled = false;
            setSignInStatus('Another operation is in progress. Try signing in again when it finishes.', true);
            return;
        }
        signInButton.disabled = true;
        try {
            await portalOperation.run({
                title: 'Set up Home Assistant connection',
                steps: guided ? root.querySelector('.ha-setup-steps') : null
            }, async function (operation) {
                var auth = null;
                var stage = 'sign-in';
                var cleanupFailed = false;
                try {
                    operation.stage('Signing in to Home Assistant', 0, guided ? 0 : 4);
                    var record = consumeHaOAuthState(callback.state);
                    haUrlField.value = record.hassUrl;
                    if (callback.error) {
                        throw new Error(callback.error === 'access_denied' ?
                            'Home Assistant sign-in was cancelled or denied.' :
                            'Home Assistant sign-in was not completed.');
                    }
                    if (!callback.code) throw new Error('Home Assistant did not return an authorization code.');
                    auth = await haExchangeAuthCode(record, callback.code);
                    operation.stage(guided ? 'Connecting to Home Assistant...' : 'Creating a long-lived token', 1, guided ? 0 : 4);
                    stage = 'connection';
                    var deviceName = window.deviceConfig &&
                        (window.deviceConfig.device_name_sanitized || window.deviceConfig.device_name);
                    var token = usesToken ? await haRequestLongLivedToken(
                        auth,
                        deviceName,
                        record.state,
                        function () { stage = 'token'; }
                    ) : '';
                    if (usesToken && (typeof token !== 'string' || !token || token.length >= 184)) {
                        throw new Error('Home Assistant returned an invalid long-lived token.');
                    }
                    pendingHaSignIn = { url: record.hassUrl, token: token, auth: auth };
                    window.__haPendingSignIn = pendingHaSignIn;
                    auth = null;
                    updatePendingHaSignIn();
                    if (guided && root.isConnected) onConfig(window.deviceConfig);
                    stage = 'save';
                    if (!await saveHaApiSettings(operation, 4)) {
                        throw new Error('The token could not be saved to this device.');
                    }
                } catch (error) {
                    if (auth) {
                        try {
                            await revokeTemporaryHaAuth(auth);
                        } catch (revokeError) {
                            cleanupFailed = true;
                        } finally {
                            clearHaAuth(auth);
                        }
                    }
                    var message;
                    if (stage === 'save') {
                        message = 'The token was created but could not be saved to this device. Use Retry saving token before leaving or reloading.';
                    } else if (stage === 'token' && error && /already exists|already in use|duplicate/i.test(error.message || '')) {
                        message = 'Home Assistant already has a token with this name. Remove it from your Home Assistant profile and try again.';
                    } else if (error && error.message === 'Home Assistant sign-in was cancelled or denied.') {
                        message = error.message;
                    } else if (error && error.message === 'Home Assistant sign-in was not completed.') {
                        message = error.message;
                    } else if (error && error.message === 'The Home Assistant sign-in response is invalid or expired.') {
                        message = error.message;
                    } else if (error && error.message === 'Home Assistant did not return an authorization code.') {
                        message = error.message;
                    } else if (error && error.message === 'Home Assistant returned an invalid long-lived token.') {
                        message = error.message;
                    } else if (stage === 'token') {
                        message = 'Home Assistant could not create the token. Check permissions and network access. If HA reports a duplicate name, remove that token from your HA profile and try again.';
                    } else {
                        message = 'Home Assistant sign-in failed. Check the URL, permissions, and network, then try again.';
                    }
                    if (cleanupFailed) {
                        message += ' Temporary sign-in cleanup could not be confirmed; remove it from your Home Assistant profile.';
                    }
                    if (guided) {
                        message = stage === 'save' ?
                            'We could not save the connection. Keep this page open and try again.' :
                            'Sign-in was not completed. Check the Home Assistant URL and try again.';
                        if (cleanupFailed) message += ' Remove the temporary sign-in authorization from your Home Assistant profile.';
                    }
                    setSignInStatus(message, true);
                    throw new Error(message);
                }
            });
        } catch (error) {
            setSignInStatus('Could not show sign-in progress. Reload this page and try again.', true);
        }
        signInButton.disabled = !!pendingHaSignIn;
    }

    async function retryPendingHaSignIn() {
        if (!pendingHaSignIn) return;
        try {
            await portalOperation.run({
                title: guided ? 'Connect to Home Assistant' : 'Save Home Assistant token',
                steps: guided ? root.querySelector('.ha-setup-steps') : null
            }, async function (operation) {
                if (!await saveHaApiSettings(operation, 2)) {
                    throw new Error(guided ? 'We could not save the connection. Keep this page open and try again.' :
                        'The token could not be saved to this device. Try again.');
                }
            });
        } catch (error) {
            setSignInStatus('Could not show save progress. Please try again.', true);
        }
    }

    registerConfigFields(['ha_url', 'ha_token']);
    loadConfig().then(function (config) {
        if (!root.isConnected) return;
        var loading = document.getElementById('ha-settings-loading');
        if (!config) {
            loading.textContent = 'Settings unavailable. Leave and return to try again.';
            var failedCallback = window.__haSignInCallback;
            window.__haSignInCallback = null;
            if (failedCallback && typeof failedCallback.state === 'string' && /^[a-f0-9]{64}$/.test(failedCallback.state)) {
                sessionStorage.removeItem('ha-oauth-' + failedCallback.state);
                setSignInStatus('Settings are unavailable. Reload this page and sign in again.', true);
            }
            return;
        }
        loading.hidden = true;
        document.getElementById('ha-server-settings').disabled = false;
        haUpdateExternalLinks(root, config);
        updatePendingHaSignIn();
        onConfig(config);
        var callback = window.__haSignInCallback;
        window.__haSignInCallback = null;
        if (callback) completeHaSignIn(callback);
    });
    if (!guided) {
        haUrlField.addEventListener('input', function () {
            haUpdateExternalLinks(root, window.deviceConfig || {});
        });
    }
    root.querySelectorAll('#ha-server-save-btn, #ha-url-save-btn').forEach(function (button) {
        button.addEventListener('click', function () { return saveHaApiSettings(); });
    });
    signInButton.addEventListener('click', beginHaSignIn);
    retrySignInButton.addEventListener('click', retryPendingHaSignIn);
    if (!guided) {
        var usesUrl = usesToken;
        var help = usesToken ? 'Required for ' + haServerFeatures().join(', ') + '.' : '';
        // @portal-if HAS_HA_VOICE && HAS_SOUND_PLAYER
        usesUrl = true;
        help += (help ? ' ' : '') + 'Spoken satellite replies need only the Home Assistant URL.';
        // @portal-endif
        document.getElementById('ha-server-access').hidden = !usesUrl;
        document.getElementById('ha-url-save-btn').hidden = usesToken;
        document.getElementById('ha-signin-section').hidden = !usesToken;
        document.getElementById('ha-manual-token-settings').hidden = !usesToken;
        document.getElementById('ha_token_status').hidden = !usesToken;
        haTokenField.closest('.mb-3').hidden = !usesToken;
        haTokenField.disabled = !usesToken;
        document.getElementById('ha-server-help').textContent = help;
    }
}

window.init_ha_connection_fragment = function () {
    var root = document.getElementById('ha-connection-root');
    document.getElementById('ha-connection-features').textContent = 'Enables ' + haNativeFeatures().join(', ') + '.';
    var keyField = document.getElementById('ha_api_key');
    var keySettings = document.getElementById('ha-key-settings');
    var keyController;
    var disposed = false;
    var polling = false;
    haInitServerSettings(root, function (config) {
        keySettings.disabled = false;
        haUpdatePairing(config);
        if (!polling) {
            polling = true;
            haPollStatus(root, document.getElementById('ha-connection-status'), haUpdatePairing, config);
        }
    });
    function disposeKey() {
        disposed = true;
        if (keyController) keyController.abort();
        keyField.value = '';
        window.removeEventListener('portal-fragment-leave', disposeKey);
    }
    window.addEventListener('portal-fragment-leave', disposeKey);
    async function readKey() {
        if (keyField.dataset.draft === 'true') return keyField.value;
        keyController = new AbortController();
        var deadline = setTimeout(function () { if (keyController) keyController.abort(); }, 8000);
        try {
            var response = await fetch('/api/ha/key', {
                method: 'POST', headers: { 'X-Portal-Key': 'reveal' },
                cache: 'no-store', signal: keyController.signal
            });
            var result = await response.json();
            if (!response.ok) throw new Error(result.error || 'Could not retrieve the saved key.');
            if (typeof result.key !== 'string' || !/^[A-Za-z0-9+/]{42}[AEIMQUYcgkosw048]=$/.test(result.key))
                throw new Error('The saved key response is invalid.');
            return result.key;
        } finally {
            clearTimeout(deadline);
            keyController = null;
        }
    }
    async function useKey(copy) {
        keySettings.disabled = true;
        try {
            var key = await readKey();
            if (disposed || !root.isConnected) return;
            if (copy) {
                await copyTextToClipboard(key);
                if (!disposed) showMessage('Encryption key copied.', 'success');
            } else {
                keyField.value = key;
                keyField.type = 'text';
                document.getElementById('ha-api-reveal').textContent = 'Hide';
            }
        } catch (error) {
            if (!disposed) showMessage('Could not ' + (copy ? 'copy' : 'reveal') + ' the encryption key: ' +
                (error.name === 'AbortError' ? 'request timed out' : error.message), 'error');
        } finally {
            if (!disposed) keySettings.disabled = false;
        }
    }
    document.getElementById('ha-api-generate').addEventListener('click', function () {
        try {
            var bytes = new Uint8Array(32);
            crypto.getRandomValues(bytes);
            keyField.type = 'text';
            keyField.value = btoa(String.fromCharCode.apply(null, bytes));
            keyField.dataset.draft = 'true';
            document.getElementById('ha-api-reveal').textContent = 'Hide';
            document.getElementById('ha-api-save-btn').hidden = false;
            document.getElementById('ha_api_key_status').textContent =
                'New key not saved. Save and restart to activate it.';
        } catch (error) {
            showMessage('Could not generate an encryption key: ' + error.message, 'error');
        }
    });
    document.getElementById('ha-api-reveal').addEventListener('click', function () {
        if (keyField.type === 'text') {
            keyField.type = 'password';
            if (keyField.dataset.draft !== 'true') keyField.value = '';
            document.getElementById('ha-api-reveal').textContent = 'Reveal';
        } else {
            return useKey(false);
        }
    });
    document.getElementById('ha-api-copy').addEventListener('click', function () { return useKey(true); });
    document.getElementById('ha-api-save-btn').addEventListener('click', async function () {
        if (keyField.dataset.draft !== 'true') return;
        keySettings.disabled = true;
        try {
            // Individual controls stay enabled so the shared save helper includes the draft.
            if (await saveFragmentConfig(true, ['ha_api_key'], validateHaApiKey)) {
                window.deviceConfig.ha_api_key_set = true;
                window.deviceConfig.ha_api_status = 'Ready to add in Home Assistant.';
                if (!disposed) {
                    updateHaApiSettings(window.deviceConfig);
                    document.getElementById('ha_api_key_status').textContent =
                        'Key saved. After restarting, copy the key and paste it when Home Assistant asks for it.';
                }
            }
        } finally {
            if (!disposed) keySettings.disabled = false;
        }
    });
    document.getElementById('ha-api-reset').addEventListener('click', async function () {
        if (!confirm('Clear the encryption key and restart? Home Assistant disconnects until you add the device again. If it is still listed in Home Assistant, delete it there first.'))
            return;
        var clearField = document.getElementById('ha_api_key_clear');
        clearField.checked = true;
        keySettings.disabled = true;
        try {
            if (await saveFragmentConfig(true, ['ha_api_key_clear'])) {
                window.deviceConfig.ha_api_key_set = false;
                window.deviceConfig.ha_api_status = 'Ready to add in Home Assistant.';
                keyField.value = '';
                keyField.dataset.draft = '';
                updateHaApiSettings(window.deviceConfig);
            }
        } finally {
            clearField.checked = false;
            if (!disposed) keySettings.disabled = false;
        }
    });
    // @portal-if HAS_DISPLAY || HAS_BUTTON
    document.getElementById('ha-action-permission').hidden = false;
    // @portal-endif
};

// @portal-if HAS_CAMERA
window.init_ha_camera_fragment = function () {
    [['stream', '/api/camera/stream'], ['snapshot', '/api/camera/snapshot.jpg']].forEach(function (entry) {
        var field = document.getElementById('ha-camera-' + entry[0] + '-url');
        field.value = window.location.origin + entry[1];
        document.getElementById('ha-camera-' + entry[0] + '-copy').addEventListener('click', async function () {
            try {
                await copyTextToClipboard(field.value);
                showMessage('URL copied.', 'success');
            } catch (error) {
                showMessage('Could not copy the URL. Select and copy it manually.', 'error');
            }
        });
    });
};
// @portal-endif

// @portal-if HAS_HA_VOICE
window.init_ha_voice_fragment = function () {
    var root = document.getElementById('ha-voice-settings');
    // @portal-if HAS_SOUND_PLAYER
    document.getElementById('ha-voice-start-settings').hidden = false;
    // @portal-endif
    loadConfig().then(function (config) {
        if (!root.isConnected) return;
        var loading = document.getElementById('ha-voice-loading');
        if (!config) {
            loading.textContent = 'Settings unavailable. Leave and return to try again.';
            return;
        }
        loading.hidden = true;
        root.disabled = false;
    });
    // @portal-if HAS_SOUND_PLAYER
    document.getElementById('ha-voice-save-btn').addEventListener('click', function () {
        return saveFragmentConfig(function (config) {
            return config.ha_satellite_allow_start_conversation !==
                window.deviceConfig.ha_satellite_allow_start_conversation_active;
        }, ['ha_satellite_allow_start_conversation']);
    });
    // @portal-endif
};
// @portal-endif
// @portal-endif

// ============================================================================
// Volume
// ============================================================================

// @portal-if HAS_AUDIO
window.init_volume_fragment = function () {
    var idleMute = document.getElementById('audio_idle_mute');
    if (idleMute) idleMute.addEventListener('change', updateAmplifierSettings);
    var slider = document.getElementById('audio_volume');
    if (slider) slider.addEventListener('input', handleVolumeChange);
    initConfigFragment('volume-save-btn', false);
};

// ============================================================================
// Button Feedback
// ============================================================================

window.init_feedback_fragment = function () {
    initConfigFragment('feedback-save-btn', false);
};
// @portal-endif

// ============================================================================
// Alert Sounds
// ============================================================================

// @portal-if HAS_SOUND_PLAYER
window.init_sounds_fragment = function () {
    portalFileManagerMount(document.getElementById('sound-file-manager'), 'sounds');
};
// @portal-endif

// ============================================================================
// Sensor Data
// ============================================================================

window.init_sensor_data_fragment = function () {
    // Sensor badges are populated by health widget polling
    if (typeof initHealthWidget === 'function') initHealthWidget();
};

// ============================================================================
// Thresholds
// ============================================================================

window.init_thresholds_fragment = function () {
    // Save button wired — backend API implementation pending
    var btn = document.getElementById('thresholds-save-btn');
    if (btn) btn.addEventListener('click', function () { saveFragmentConfig(false); });
};

// ============================================================================
// OTA Update (online)
// ============================================================================

window.init_ota_update_fragment = function () {
    // Populate GitHub Pages link
    getDeviceInfo().then(function (info) {
        if (typeof updateOnlineUpdateSection === 'function') updateOnlineUpdateSection(info);
    });
};

// ============================================================================
// Manual Upload
// ============================================================================

window.init_manual_upload_fragment = function () {
    var fileInput = document.getElementById('firmware-file');
    if (fileInput) fileInput.addEventListener('change', handleFileSelect);
    var uploadBtn = document.getElementById('upload-btn');
    if (uploadBtn) uploadBtn.addEventListener('click', uploadFirmware);
    var modeBtn = document.getElementById('ota-mode-btn');
    if (modeBtn) modeBtn.addEventListener('click', bootIntoOtaMode);
    getDeviceInfo().then(function (info) {
        if (!info || !info.ota_mode) return;
        var control = document.getElementById('ota-mode-control');
        var active = document.getElementById('ota-mode-active');
        if (control) control.style.display = 'none';
        if (active) active.style.display = '';
    });
};

// ============================================================================
// Version Info
// ============================================================================

window.init_version_info_fragment = function () {
    var set = function (id, val) {
        var el = document.getElementById(id);
        if (el) el.textContent = val || '—';
    };
    getDeviceInfo().then(function (info) {
        if (!info) return;
        set('vi-firmware', info.version);
        set('vi-chip', info.chip_model);
        set('vi-cores', info.chip_cores);
        set('vi-freq', info.cpu_freq ? info.cpu_freq + ' MHz' : null);
        set('vi-flash', info.flash_chip_size ? (info.flash_chip_size / 1048576).toFixed(0) + ' MB' : null);
        set('vi-psram', info.psram_size ? (info.psram_size / 1048576).toFixed(1) + ' MB' : null);
        set('vi-sdk', info.idf_version);
        set('vi-device-name', info.hostname);
    });
    fetchHealthOnce().then(function (h) {
        if (!h) return;
        set('vi-ip', h.ip_address);
    });
};

// ============================================================================
// Pad Editor
// ============================================================================

// @portal-if HAS_DISPLAY
window.init_pad_editor_fragment = function () {
    if (typeof loadConfig === 'function') loadConfig();
    if (typeof padInit === 'function') padInit();
    if (typeof bindingInitStaticInputs === 'function') bindingInitStaticInputs();
};

// ============================================================================
// Defaults and typography
// ============================================================================

async function initDefaultsFragment(buttonId, section) {
    if (typeof bindingInitStaticInputs === 'function') bindingInitStaticInputs();
    var btn = document.getElementById(buttonId);
    if (btn) btn.disabled = true;
    try {
        if (section !== 'fonts' && typeof namedColorsLoad === 'function') await namedColorsLoad();
        await padLoadButtonDefaultsFromDevice();
        if (btn && document.getElementById(buttonId) === btn) btn.disabled = false;
        if (section === 'fonts') {
            var library = document.getElementById('fonts-library');
            var unavailable = document.getElementById('fonts-unavailable');
            if (library) library.hidden = !PAD_TYPOGRAPHY_STATUS.ttf_supported;
            if (unavailable) unavailable.hidden = !!PAD_TYPOGRAPHY_STATUS.ttf_supported;
            // @portal-if HAS_TTF_FONTS
            if (PAD_TYPOGRAPHY_STATUS.ttf_supported && typeof init_fonts_library === 'function') init_fonts_library();
            // @portal-endif
        }
    } catch (error) {
        showMessage(error.message + '. Reopen this section to retry.', 'error');
    }
    if (btn) btn.addEventListener('click', function () {
        padSaveButtonDefaults(section);
    });
}

window.init_button_defaults_fragment = function () {
    return initDefaultsFragment('btn-defaults-save-btn', 'button-defaults');
};
window.init_pad_defaults_fragment = function () {
    return initDefaultsFragment('pad-defaults-save-btn', 'pad-defaults');
};
window.init_fonts_fragment = function () {
    return initDefaultsFragment('typography-save-btn', 'fonts');
};
// @portal-endif

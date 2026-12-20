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
        // @portal-if HAS_MQTT
        'mqtt_host', 'mqtt_port', 'mqtt_username', 'mqtt_password', 'mqtt_publish_scope',
        // @portal-endif
        'operating_mode', 'duty_cycle_wake_seconds', 'mqtt_publish_interval_seconds',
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
        'screen_saver_wake_on_touch', 'screen_saver_wake_binding',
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

    // Validate binding fields if available
    if (typeof bindingValidateHomeConfig === 'function') {
        var bv = bindingValidateHomeConfig();
        if (!bv.valid) {
            showMessage(bv.count + ' binding error' + (bv.count > 1 ? 's' : '') + ' — check highlighted fields', 'error');
            return;
        }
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
        el = document.getElementById('welcome-mqtt-status');
        if (el) el.textContent = h.mqtt_connected ? 'Connected' : 'Disconnected';
        el = document.getElementById('welcome-mqtt-detail');
        if (el) el.textContent = h.mqtt_enabled ? '' : 'Not enabled';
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
        var isDutyMqtt = (mode === 'duty_cycle_mqtt');
        var isDutyBle = (mode === 'duty_cycle_ble');
        var isDutyEpaper = (mode === 'duty_cycle_epaper_frame');
        var isAnyDuty = isDutyMqtt || isDutyBle || isDutyEpaper;

        var dc = document.getElementById('duty-cycle-settings');
        if (dc) dc.style.display = isAnyDuty ? '' : 'none';
        // Wi-Fi backoff is meaningless for BLE.
        var backoff = document.getElementById('wifi-backoff-row');
        if (backoff) backoff.style.display = (isDutyMqtt || isDutyEpaper) ? '' : 'none';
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
// MQTT Triggers
// ============================================================================

// @portal-if HAS_MQTT && (HAS_DISPLAY || HAS_BUTTON)
window.init_mqtt_triggers_fragment = function () {
    if (typeof initMqttTriggers === 'function') initMqttTriggers();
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
// MQTT
// ============================================================================

// @portal-if HAS_MQTT
window.init_mqtt_fragment = function () {
    initConfigFragment('mqtt-save-btn', true);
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

// @portal-if HAS_HA_NATIVE_API
var HA_API_FIELDS = ['ha_api_key', 'ha_api_key_clear',
    // @portal-if HAS_HA_ASSIST_SATELLITE
    'ha_assist_transport', 'ha_satellite_allow_start_conversation',
    // @portal-endif
];

function updateHaApiSettings(config) {
    if (typeof config.ha_api_status !== 'string') return;
    createHaApiSection(config.ha_assist_transport_active !== undefined);
    var status = document.getElementById('ha-api-status');
    if (!status) return;
    status.textContent = config.ha_api_status;
    document.getElementById('ha_api_key_clear').checked = false;
    document.getElementById('ha_api_key').type = 'password';
    updateWriteOnlySecretField('ha_api_key', 'ha_api_key_status', config.ha_api_key_set === true,
        'No key saved.', 'key');
    // @portal-if HAS_HA_ASSIST_SATELLITE
    var active = document.getElementById('ha-satellite-active');
    if (!active) return;
    var mode = document.getElementById('ha_assist_transport');
    mode.value = config.ha_assist_transport === 'satellite' ? 'satellite' : 'direct';
    var allowStart = document.getElementById('ha_satellite_allow_start_conversation');
    allowStart.checked = config.ha_satellite_allow_start_conversation !== false;
    var text = 'Active transport: ' + (config.ha_assist_transport_active === 'satellite' ? 'Satellite' : 'Direct') + '.';
    if (config.ha_assist_transport && config.ha_assist_transport !== config.ha_assist_transport_active) {
        text += ' The saved transport applies after restart.';
    }
    if (config.ha_satellite_status) text += ' ' + config.ha_satellite_status;
    active.textContent = text;
    // @portal-endif
}

function validateHaApiFields(config) {
    var key = config.ha_api_key.trim();
    config.ha_api_key = key;
    if (key && !/^[A-Za-z0-9+/]{42}[AEIMQUYcgkosw048]=$/.test(key)) {
        return { valid: false, message: 'The encryption key must be 32 bytes in base64 (44 characters ending in =).' };
    }
    if (key && config.ha_api_key_clear) {
        return { valid: false, message: 'Enter a new encryption key or remove the saved key, not both.' };
    }
    // @portal-if HAS_HA_ASSIST_SATELLITE
    var saved = window.deviceConfig || {};
    var hasKey = key || (!config.ha_api_key_clear && saved.ha_api_key_set === true);
    if (config.ha_assist_transport === 'satellite' && !hasKey) {
        return { valid: false, message: 'Satellite mode needs an encryption key.' };
    }
    // @portal-endif
    return { valid: true };
}

function haApiSaved(config) {
    var saved = window.deviceConfig || {};
    var changed = !!config.ha_api_key || (config.ha_api_key_clear && saved.ha_api_key_set === true);
    if (config.ha_api_key) saved.ha_api_key_set = true;
    else if (config.ha_api_key_clear) saved.ha_api_key_set = false;
    // @portal-if HAS_HA_ASSIST_SATELLITE
    if (config.ha_assist_transport !== undefined) {
        saved.ha_assist_transport = config.ha_assist_transport;
        saved.ha_satellite_allow_start_conversation = config.ha_satellite_allow_start_conversation;
        changed = changed || config.ha_assist_transport !== saved.ha_assist_transport_active ||
            config.ha_satellite_allow_start_conversation !== saved.ha_satellite_allow_start_conversation_active;
    }
    // @portal-endif
    updateHaApiSettings(saved);
    return changed;
}

function createHaApiSection(showVoice) {
    var anchor = document.getElementById('ha-rest-section');
    if (!anchor || document.getElementById('ha-api-section')) return;
    var card = document.createElement('div');
    card.className = 'card mb-3';
    card.id = 'ha-api-section';
    card.innerHTML =
        '<div class="card-header"><h5 class="mb-0">ESPHome Connection</h5></div>' +
        '<div class="card-body">' +
        '<p class="small">Generate or enter an encryption key, save, and restart the device. ' +
        'In Home Assistant, add the discovered ESPHome device or enter its IP address (port 6053). ' +
        'Use the same key. Pairing does not need a broker, Home Assistant URL, or access token.</p>' +
        '<p class="small" id="ha-api-status" role="status">Reading connection status...</p>' +
        '<div class="mb-3"><label class="form-label" for="ha_api_key">Encryption key</label>' +
        '<div class="input-group"><input type="password" class="form-control" id="ha_api_key" ' +
        'name="ha_api_key" maxlength="44" autocomplete="off" spellcheck="false">' +
        '<button type="button" class="btn btn-outline-secondary" id="ha-api-generate">Generate</button></div>' +
        '<div class="form-text" id="ha_api_key_status"></div>' +
        '<div class="form-text">Copy a generated key before saving. Keep it private.</div>' +
        '<div class="form-check mt-2"><input class="form-check-input" type="checkbox" id="ha_api_key_clear" ' +
        'name="ha_api_key_clear"><label class="form-check-label" for="ha_api_key_clear">Remove the saved key</label></div></div>' +
        // @portal-if HAS_HA_ASSIST_SATELLITE
        (showVoice ? '<p class="small">Direct Assist uses the URL and token. Satellite Assist runs the pipeline selected in ' +
        'Home Assistant. Both use the configured URL for audio; use it only on a trusted local network.</p>' +
        '<div class="mb-3"><label class="form-label" for="ha_assist_transport">Transport</label>' +
        '<select class="form-select" id="ha_assist_transport" name="ha_assist_transport">' +
        '<option value="direct">Direct (URL and token)</option>' +
        '<option value="satellite">Satellite (ESPHome integration)</option></select>' +
        '<div class="form-text" id="ha-satellite-active" role="status" aria-live="polite"></div></div>' +
        '<div class="form-check mb-3"><input class="form-check-input" type="checkbox" ' +
        'id="ha_satellite_allow_start_conversation" name="ha_satellite_allow_start_conversation">' +
        '<label class="form-check-label" for="ha_satellite_allow_start_conversation">Allow Home Assistant to start conversations</label>' +
        '<div class="form-text">When enabled, Home Assistant can start the microphone after an announcement. ' +
        'Plain announcements remain available when disabled. This setting applies after restart.</div></div>' : '') +
        // @portal-endif
        '<div class="save-bar"><button type="button" class="btn btn-primary btn-sm" id="ha-api-save-btn">Save</button></div>' +
        '</div>';
    anchor.insertAdjacentElement('beforebegin', card);
    document.getElementById('ha-api-generate').addEventListener('click', function () {
        var bytes = new Uint8Array(32);
        crypto.getRandomValues(bytes);
        var key = document.getElementById('ha_api_key');
        key.type = 'text';
        key.value = btoa(String.fromCharCode.apply(null, bytes));
        key.dispatchEvent(new Event('input'));
    });
    document.getElementById('ha-api-save-btn').addEventListener('click', function () {
        return saveFragmentConfig(haApiSaved, HA_API_FIELDS, validateHaApiFields);
    });
}
// @portal-endif

// @portal-if HAS_MQTT || HAS_HA_LIVE || HAS_DISPLAY || HAS_BUTTON
window.init_ha_discovery_fragment = function () {
    if (typeof registerConfigFields === 'function') {
        registerConfigFields(['ha_url', 'ha_token']);
    }
    initConfigFragment('ha-save-btn', false);
    // @portal-if HAS_HA_ASSIST
    var assistHelp = document.createElement('p');
    assistHelp.className = 'text-muted small';
    assistHelp.textContent = 'The Home Assistant Voice Assistant widget also uses this URL and token. It requires local HTTP and sends microphone audio and conversation text in plaintext. Use it only on a trusted local network.';
    document.getElementById('ha_url').closest('.mb-3').appendChild(assistHelp);
    // @portal-endif
    // @portal-if HAS_HA_LIVE
    var root = document.getElementById('ha-rest-section');
    var section = document.getElementById('ha-live-section');
    var status = document.getElementById('ha-live-status');
    var counters = document.getElementById('ha-live-counters');
    var error = document.getElementById('ha-live-error');
    if (!root || !section || !status || !counters || !error) return;
    var setupHint = '. Configure the HA URL and token above.';
    // @portal-if HAS_HA_NATIVE_API
    setupHint = '. Pair the ESPHome connection above.';
    document.getElementById('ha-rest-help').textContent = 'The URL and token are optional. They serve ' +
        'Sparkline history and the Pad Editor entity picker' +
        // @portal-if HAS_HA_ASSIST
        ', and the Direct Voice Assistant' +
        // @portal-endif
        '. Live bindings and service actions use the ESPHome connection. A successful Save applies the ' +
        'URL and token without reboot.';
    document.getElementById('ha-live-help').innerHTML = 'Home Assistant forwards these values over the ' +
        'ESPHome connection. An empty path, <code>.</code>, or <code>state</code> reads the state; ' +
        '<code>attributes.&lt;name&gt;</code> reads one top-level attribute as text.';
    document.getElementById('ha-live-limits').textContent = 'Formatting and fallbacks follow MQTT binding ' +
        'rules. Unknown, unavailable, removed, or disconnected values use the fallback. Limits: 64 entity ' +
        'states or attributes, 255 characters each; lists and nested attribute paths are not supported.';
    // @portal-endif
    var disposed = false;
    var timer = 0;
    var controller = null;

    function dispose() {
        disposed = true;
        clearTimeout(timer);
        if (controller) controller.abort();
        window.removeEventListener('portal-fragment-leave', dispose);
    }

    async function poll() {
        if (disposed || !root.isConnected) return;
        if (document.hidden) {
            timer = setTimeout(poll, 5000);
            return;
        }
        controller = new AbortController();
        var deadline = setTimeout(function () { controller.abort(); }, 8000);
        try {
            var response = await fetch('/api/ha/live', { signal: controller.signal, cache: 'no-store' });
            if (!response.ok) throw new Error('HTTP ' + response.status);
            var live = await response.json();
            if (disposed || !root.isConnected) return;
            status.textContent = 'State: ' + live.state + ' — ' +
                (live.connected ? 'connected' : 'not connected') +
                (live.configured ? '' : setupHint);
            counters.textContent = 'Entities: ' + live.entity_count + ' / 64 · Messages: ' +
                live.messages + ' · Reconnects: ' + live.reconnects;
            error.textContent = live.last_error || '';
        } catch (err) {
            if (disposed || !root.isConnected) return;
            status.textContent = 'Live connection status unavailable.';
            counters.textContent = '';
            error.textContent = 'Could not load live status: ' +
                (err.name === 'AbortError' ? 'request timed out' : err.message);
        } finally {
            clearTimeout(deadline);
            controller = null;
            if (!disposed && root.isConnected) timer = setTimeout(poll, 5000);
        }
    }

    window.addEventListener('portal-fragment-leave', dispose);
    controller = new AbortController();
    var configDeadline = setTimeout(function () { if (controller) controller.abort(); }, 8000);
    fetch('/api/config', { signal: controller.signal, cache: 'no-store' })
        .then(function (response) {
            if (!response.ok) throw new Error('HTTP ' + response.status);
            return response.json();
        })
        .then(function (config) {
            clearTimeout(configDeadline);
            controller = null;
            if (disposed || !root.isConnected) return;
            if (!config.caps || config.caps.ha_live !== true) return;
            section.hidden = false;
            section.classList.remove('d-none');
            poll();
        })
        .catch(function (err) {
            if (!disposed && root.isConnected) showMessage('Could not check live HA support: ' +
                (err.name === 'AbortError' ? 'request timed out' : err.message), 'error');
        })
        .finally(function () { clearTimeout(configDeadline); });
    // @portal-endif
};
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

window.init_wake_word_fragment = function () {
    var base = '/api/component/wake-word/config';
    var enabled = document.getElementById('wake-word-enabled');
    var model = document.getElementById('wake-word-model');
    var status = document.getElementById('wake-word-status');
    var saveButton = document.getElementById('wake-word-save-btn');
    var actionPrefixes = actionEditorSlotPrefixes('wake-word-action-').slice(0, 3);
    var actionsLoaded = false;
    saveButton.disabled = true;

    function showStatus(info) {
        if (!info) return;
        var text = 'Detector: ' + info.state + '. Detections since boot: ' + info.detections + '.';
        if (info.detections) {
            text += ' Last ' + Math.round(info.last_detection_age_ms / 1000) + ' s ago (confidence ' +
                Math.round(info.last_probability / 2.55) + '%).';
        }
        if (info.inference_us) text += ' Inference ' + (info.inference_us / 1000).toFixed(1) + ' ms.';
        status.textContent = text;
    }

    fetch(base).then(function (response) {
        if (!response.ok) throw new Error('Wake word configuration unavailable');
        return response.json();
    }).then(function (config) {
        enabled.checked = !!config.enabled;
        (config.models || []).forEach(function (entry) {
            var option = document.createElement('option');
            option.value = entry.id;
            option.textContent = entry.phrase;
            model.appendChild(option);
        });
        model.value = config.model;
        showStatus(config.status);
        return getDeviceInfo().then(function () {
            actionEditorListRender('wake-word-action-editors', actionPrefixes, null,
                { actionOptions: { operations: true } });
            actionEditorListLoad(actionPrefixes, config.actions || []);
            actionEditorWireFragment(actionPrefixes);
            actionsLoaded = true;
            saveButton.disabled = false;
            actionConfigShowReset(config);
        });
    }).catch(function (error) {
        alert(error.message);
    });

    saveButton.addEventListener('click', function () {
        if (!actionsLoaded) return;
        saveButton.disabled = true;
        var body;
        try {
            body = JSON.stringify({
                action_format_version: 1,
                enabled: enabled.checked,
                model: model.value,
                actions: actionEditorListBuild(actionPrefixes)
            });
        } catch (error) {
            if (!actionEditorHandleError(error)) alert(error.message);
            saveButton.disabled = false;
            return;
        }
        fetch(base, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: body
        }).then(function (response) {
            if (!response.ok) throw new Error('Unable to save wake word settings');
            saveButton.textContent = 'Wake word settings saved';
        }).catch(function (error) {
            if (!actionEditorHandleError(error)) alert(error.message);
        }).finally(function () {
            saveButton.disabled = false;
            setTimeout(function () { saveButton.textContent = 'Save wake word settings'; }, 2000);
        });
    });
};

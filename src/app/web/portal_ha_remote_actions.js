const HA_REMOTE_ACTION_PREFIXES = [1, 2, 3].map(function(index) {
    return actionEditorSlotPrefixes('ha-remote-' + index + '-action-');
});
var haRemoteActionsLoaded = false;

window.init_ha_remote_actions_fragment = async function() {
    haRemoteActionsLoaded = false;
    const saveButton = document.getElementById('ha-remote-actions-save');
    saveButton.disabled = true;
    try {
        await getDeviceInfo();
        const container = document.getElementById('ha-remote-action-editors');
        container.innerHTML = HA_REMOTE_ACTION_PREFIXES.map(function(prefixes, index) {
            return '<details class="editor-group"><summary>Remote action ' + (index + 1) +
                '</summary><div class="editor-group-body" id="ha-remote-list-' + index + '"></div></details>';
        }).join('');
        HA_REMOTE_ACTION_PREFIXES.forEach(function(prefixes, index) {
            actionEditorListRender('ha-remote-list-' + index, prefixes, null,
                { actionOptions: { operations: true } });
        });
        const response = await fetch('/api/component/ha-remote-actions/config');
        const data = await response.json();
        if (!response.ok) throw new Error(data.error || 'Home Assistant actions are unavailable');
        if (data.action_format_version !== 1 || !Array.isArray(data.buttons) || data.buttons.length !== 3 ||
            data.buttons.some(function(button) { return !button || !Array.isArray(button.actions); }))
            throw new Error('Invalid Home Assistant action configuration');
        HA_REMOTE_ACTION_PREFIXES.forEach(function(prefixes, index) {
            actionEditorListLoad(prefixes, data.buttons[index].actions);
        });
        actionEditorWireFragment(HA_REMOTE_ACTION_PREFIXES.flat());
        actionConfigShowReset(data);
        haRemoteActionsLoaded = true;
        saveButton.disabled = false;
    } catch (err) {
        console.error('Failed to load Home Assistant actions:', err);
        showMessage('Could not load Home Assistant actions: ' + err.message, 'error');
    }
};

async function saveHaRemoteActions() {
    if (!haRemoteActionsLoaded) {
        showMessage('Load Home Assistant actions before saving.', 'error');
        return;
    }
    const saveButton = document.getElementById('ha-remote-actions-save');
    try {
        const payload = {
            action_format_version: 1,
            buttons: HA_REMOTE_ACTION_PREFIXES.map(function(prefixes) {
                return { actions: actionEditorListBuild(prefixes) };
            })
        };
        saveButton.disabled = true;
        const response = await fetch('/api/component/ha-remote-actions/config', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(payload)
        });
        const result = await response.json();
        if (!response.ok) throw new Error(result.error || 'Home Assistant actions could not be saved');
        showMessage('Home Assistant actions saved', 'success');
    } catch (err) {
        if (actionEditorHandleError(err)) return;
        console.error('Failed to save Home Assistant actions:', err);
        showMessage('Could not save Home Assistant actions: ' + err.message, 'error');
    } finally {
        saveButton.disabled = false;
    }
}

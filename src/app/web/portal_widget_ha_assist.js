(() => {
    const prefix = 'pad-edit-ha-assist-';
    const labels = [
        ['idle', 'Ask Home Assistant'], ['connecting', 'Connecting...'], ['listening', 'Listening...'],
        ['thinking', 'Thinking...'], ['answering', 'Answering...'], ['reply', 'Reply'], ['error', "Couldn't help"]
    ];
    const fail = (name, message) => {
        throw Object.assign(new Error(message), { fieldIds: [prefix + name] });
    };

    padRegisterWidgetEditor({
        type: 'ha_assist',
        available: info => !!(info && info.widget_catalog && info.widget_catalog.some(widget => widget.type === 'ha_assist')),
        sections: [{ id: 'pad-edit-ha-assist-section', tab: 'Content' }],
        actions: { tap: false, longPress: false },
        init: () => {
            const speechAvailable = deviceInfoCache?.has_audio === true && deviceInfoCache.has_sound_player === true;
            if (!speechAvailable) {
                document.getElementById(prefix + 'speak').disabled = true;
                document.getElementById(prefix + 'speak-help').textContent =
                    'This firmware cannot play MP3 replies. Replies appear as text; your saved speech preference is kept.';
            }
        },
        fields: [
            { id: prefix + 'listen-sound', key: 'widget_ha_assist_listen_sound', kind: 'checkbox', default: true },
            { id: prefix + 'thinking-sound', key: 'widget_ha_assist_thinking_sound', kind: 'checkbox', default: true },
            { id: prefix + 'speak', key: 'widget_ha_assist_speak', kind: 'checkbox', default: false },
            { id: prefix + 'font-size', key: 'widget_ha_assist_font_size', kind: 'number', default: 0 },
            { id: prefix + 'icon-size', key: 'widget_ha_assist_icon_size_pct', kind: 'number', default: 0 },
            { id: prefix + 'icon-position', key: 'widget_ha_assist_icon_position', kind: 'text', default: 'auto' },
            ...labels.map(([name]) => ({
                id: prefix + 'label-' + name, key: 'widget_ha_assist_label_' + name, kind: 'text', default: ''
            }))
        ],
        build(button) {
            delete button.widget_ha_assist_popup;
            const font = button.widget_ha_assist_font_size;
            if (!Number.isInteger(font) || font < 0 || font > 512)
                fail('font-size', 'Text size must be a whole number from 0 to 512');
            const icon = button.widget_ha_assist_icon_size_pct;
            if (!Number.isInteger(icon) || icon < 0 || icon > 100 || (icon > 0 && icon < 10))
                fail('icon-size', 'Icon size must be 0 or a whole number from 10 to 100');
            if (!['auto', 'top', 'left'].includes(button.widget_ha_assist_icon_position))
                fail('icon-position', 'Choose Automatic, Top, or Left');
            labels.forEach(([name]) => {
                const value = button['widget_ha_assist_label_' + name];
                if (value !== undefined && new TextEncoder().encode(value).length > 64)
                    fail('label-' + name, 'Labels can be at most 64 bytes');
            });
        }
    });
})();

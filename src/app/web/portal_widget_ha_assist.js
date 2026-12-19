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
        sections: [
            { id: 'pad-edit-ha-assist-pipeline-section', tab: 'Content' },
            { id: 'pad-edit-ha-assist-volume-section', tab: 'Content' },
            { id: 'pad-edit-ha-assist-appearance-section', tab: 'Content' },
            { id: 'pad-edit-ha-assist-labels-section', tab: 'Content' }
        ],
        actions: { tap: false, longPress: false },
        init: () => {
            const speechAvailable = deviceInfoCache?.has_audio === true && deviceInfoCache.has_sound_player === true;
            document.getElementById(prefix + 'reply-volume').disabled = !speechAvailable;
            document.getElementById(prefix + 'reply-volume-help').textContent = speechAvailable
                ? 'Replies always appear as text. Speaking requires an MP3 reply from Home Assistant.'
                : 'Speech playback unavailable on this board. Replies appear as text.';
        },
        fields: [
            { id: prefix + 'pipeline-id', key: 'widget_ha_assist_pipeline_id', kind: 'text', default: '' },
            ...['listen', 'thinking', 'reply'].map(name => ({
                id: prefix + name + '-volume', key: 'widget_ha_assist_' + name + '_volume', kind: 'number', default: 100
            })),
            { id: prefix + 'font-size', key: 'widget_ha_assist_font_size', kind: 'number', default: 0 },
            { id: prefix + 'icon-size', key: 'widget_ha_assist_icon_size_pct', kind: 'number', default: 0 },
            { id: prefix + 'header-layout', key: 'widget_ha_assist_header_layout', kind: 'text', default: 'top' },
            ...labels.map(([name]) => ({
                id: prefix + 'label-' + name, key: 'widget_ha_assist_label_' + name, kind: 'text', default: ''
            }))
        ],
        build(button) {
            const pipelineId = button.widget_ha_assist_pipeline_id || '';
            if (new TextEncoder().encode(pipelineId).length > 255 || pipelineId.includes('\0'))
                fail('pipeline-id', 'Pipeline ID can be at most 255 bytes');
            for (const name of ['listen', 'thinking', 'reply']) {
                const volume = button['widget_ha_assist_' + name + '_volume'];
                if (!Number.isInteger(volume) || volume < 0 || volume > 500)
                    fail(name + '-volume', 'Volume must be a whole number from 0 to 500');
            }
            const font = button.widget_ha_assist_font_size;
            if (!Number.isInteger(font) || font < 0 || font > 512)
                fail('font-size', 'Text size must be a whole number from 0 to 512');
            const icon = button.widget_ha_assist_icon_size_pct;
            if (!Number.isInteger(icon) || icon < 0 || icon > 100 || (icon > 0 && icon < 10))
                fail('icon-size', 'Icon size must be 0 or a whole number from 10 to 100');
            if (!['left', 'top'].includes(button.widget_ha_assist_header_layout))
                fail('header-layout', 'Header layout must be left or top');
            labels.forEach(([name]) => {
                const value = button['widget_ha_assist_label_' + name];
                if (value !== undefined && new TextEncoder().encode(value).length > 64)
                    fail('label-' + name, 'Labels can be at most 64 bytes');
            });
        }
    });
})();

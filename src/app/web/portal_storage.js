function storageFormatBytes(value) {
    if (typeof value !== 'number') return '-';
    var units = ['B', 'KB', 'MB', 'GB'];
    var index = 0;
    while (value >= 1024 && index < units.length - 1) {
        value /= 1024;
        index++;
    }
    return (index === 0 ? value : value.toFixed(1)) + ' ' + units[index];
}

window.init_storage_fragment = function () {
    var root = document.getElementById('file-manager-storage');
    var statusController = new AbortController();
    var generation = 0;

    async function refreshStatus() {
        var current = ++generation;
        try {
            var response = await fetch('/api/component/storage/status', { signal: statusController.signal });
            if (!response.ok) throw new Error('Could not read storage status');
            var status = await response.json();
            if (current !== generation || statusController.signal.aborted) return;
            var backend = status.backend === 'sdmmc' ? 'SD card (SDMMC)' :
                status.backend === 'sd_spi' ? 'SD card (SPI)' : 'Internal flash (LittleFS)';
            document.getElementById('storage-backend').textContent = backend;
            document.getElementById('storage-status').textContent = status.mounted ? 'Mounted' : 'Unavailable';
            document.getElementById('storage-capacity').textContent = storageFormatBytes(status.total_bytes);
            var percent = status.total_bytes ? Math.min(100, status.used_bytes * 100 / status.total_bytes) : 0;
            document.getElementById('storage-usage-bar').style.width = percent + '%';
            document.getElementById('storage-usage-bar').textContent = Math.round(percent) + '%';
            document.getElementById('storage-usage-text').textContent = storageFormatBytes(status.used_bytes) + ' used, ' +
                storageFormatBytes(status.free_bytes) + ' free';
        } catch (error) {
            if (error.name !== 'AbortError' && current === generation) {
                document.getElementById('storage-status').textContent = error.message;
            }
        }
    }

    function dispose() {
        generation++;
        statusController.abort();
        window.removeEventListener('portal-fragment-leave', dispose);
    }
    window.addEventListener('portal-fragment-leave', dispose);
    window.portalFileManagerMount(root, 'storage', refreshStatus);
    refreshStatus();
};

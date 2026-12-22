// portal_file_manager_client.js - Shared transport for the capability-driven file API.
(function (global) {
    'use strict';

    var descriptorCache = Object.create(null);
    var UPLOAD_INACTIVITY_MS = 60000;
    var WORKER_DEADLINE_MS = 120000;
    var RESPONSE_MARGIN_MS = 5000;
    var WORKER_RETRY_MS = 250;

    function queryUrl(provider, resource, values) {
        var query = new URLSearchParams();
        Object.keys(values || {}).forEach(function (key) {
            if (values[key] !== undefined && values[key] !== null) query.set(key, values[key]);
        });
        var suffix = query.toString();
        return '/api/files/' + encodeURIComponent(provider) + '/' + resource + (suffix ? '?' + suffix : '');
    }

    async function readJson(response) {
        var body;
        try {
            body = await response.json();
        } catch (error) {
            throw new Error('File request returned an invalid response.');
        }
        if (!response.ok) {
            var failure = new Error(body && body.message ? body.message : 'File request failed.');
            failure.workerBusy = response.status === 409 && body && body.code === 'worker_busy';
            throw failure;
        }
        return body;
    }

    function capabilities(provider) {
        if (!descriptorCache[provider]) {
            descriptorCache[provider] = fetch(queryUrl(provider, 'capabilities'))
                .then(readJson)
                .catch(function (error) {
                    delete descriptorCache[provider];
                    throw error;
                });
        }
        return descriptorCache[provider];
    }

    function list(provider, path, sort, order, cursor, signal) {
        var controller = new AbortController();
        var timedOut = false;
        var timeout = setTimeout(function () {
            timedOut = true;
            controller.abort();
        }, WORKER_DEADLINE_MS + RESPONSE_MARGIN_MS);
        var cancel = function () { controller.abort(); };
        if (signal) {
            if (signal.aborted) cancel();
            else signal.addEventListener('abort', cancel, { once: true });
        }
        var url = queryUrl(provider, 'entries', {
            path: path,
            sort: sort || 'name',
            order: order || 'asc',
            cursor: cursor
        });
        async function fetchPage() {
            for (;;) {
                try {
                    return await fetch(url, { signal: controller.signal }).then(readJson);
                } catch (error) {
                    if (!error.workerBusy) throw error;
                    await new Promise(function (resolve, reject) {
                        if (controller.signal.aborted) {
                            reject(new DOMException('The operation was aborted.', 'AbortError'));
                            return;
                        }
                        var retry = setTimeout(function () {
                            controller.signal.removeEventListener('abort', abort);
                            resolve();
                        }, WORKER_RETRY_MS);
                        function abort() {
                            clearTimeout(retry);
                            reject(new DOMException('The operation was aborted.', 'AbortError'));
                        }
                        controller.signal.addEventListener('abort', abort, { once: true });
                    });
                }
            }
        }
        return fetchPage().catch(function (error) {
            if (timedOut) throw new Error('File listing timed out; refresh before retrying.');
            throw error;
        }).finally(function () {
            clearTimeout(timeout);
            if (signal) signal.removeEventListener('abort', cancel);
        });
    }

    async function listAll(provider, path, sort, order, signal) {
        var entries = [];
        var cursor = null;
        do {
            var page = await list(provider, path, sort, order, cursor, signal);
            entries.push.apply(entries, page.entries);
            cursor = page.next_cursor;
        } while (cursor);
        return entries;
    }

    function readUrl(provider, path, download) {
        return queryUrl(provider, 'file', { path: path, download: download ? '1' : undefined });
    }

    function play(assetId) {
        return fetch('/api/sounds/play?name=' + encodeURIComponent(assetId), { method: 'POST' })
            .then(readJson);
    }

    function mutate(provider, resource, path, method, signal) {
        var controller = new AbortController();
        var timedOut = false;
        var timeout = setTimeout(function () {
            timedOut = true;
            controller.abort();
        }, WORKER_DEADLINE_MS + RESPONSE_MARGIN_MS);
        var cancel = function () { controller.abort(); };
        if (signal) {
            if (signal.aborted) cancel();
            else signal.addEventListener('abort', cancel, { once: true });
        }
        return fetch(queryUrl(provider, resource, {
            path: path,
            recursive: resource === 'directory' && method === 'DELETE' ? '1' : undefined
        }), { method: method, signal: controller.signal }).then(readJson).catch(function (error) {
            if (timedOut) throw new Error('Operation outcome is unknown; refresh the listing before retrying.');
            throw error;
        }).finally(function () {
            clearTimeout(timeout);
            if (signal) signal.removeEventListener('abort', cancel);
        });
    }

    function upload(provider, path, file, onProgress) {
        var xhr = new XMLHttpRequest();
        var lastActivity = Date.now();
        var finalizingAt = 0;
        var phase = 'transfer';
        var deadlineExceeded = false;
        var cancelRequested = false;
        var settled = false;
        var timer = setInterval(function () {
            if (phase === 'transfer' && Date.now() - lastActivity > UPLOAD_INACTIVITY_MS) {
                deadlineExceeded = true;
                xhr.abort();
            } else if (phase === 'finalizing' &&
                Date.now() - finalizingAt > WORKER_DEADLINE_MS + RESPONSE_MARGIN_MS) {
                deadlineExceeded = true;
                xhr.abort();
            }
        }, 1000);
        var promise = new Promise(function (resolve, reject) {
            function settle(error, value) {
                if (settled) return;
                settled = true;
                clearInterval(timer);
                if (error) reject(error);
                else resolve(value);
            }
            xhr.open('POST', queryUrl(provider, 'file', { path: path }));
            xhr.setRequestHeader('Content-Type', 'application/octet-stream');
            xhr.upload.addEventListener('progress', function (event) {
                lastActivity = Date.now();
                if (onProgress) onProgress(event.loaded, event.lengthComputable ? event.total : file.size, false);
            });
            xhr.upload.addEventListener('load', function () {
                phase = 'finalizing';
                finalizingAt = Date.now();
                if (onProgress) onProgress(file.size, file.size, true);
            });
            xhr.addEventListener('load', function () {
                var response;
                try {
                    response = JSON.parse(xhr.responseText);
                } catch (error) {
                    settle(new Error('File upload returned an invalid response.'));
                    return;
                }
                if (xhr.status < 200 || xhr.status >= 300) {
                    settle(new Error(response && response.message ? response.message : 'File upload failed.'));
                    return;
                }
                settle(null, response);
            });
            xhr.addEventListener('error', function () {
                settle(new Error('File upload failed due to a network error.'));
            });
            xhr.addEventListener('abort', function () {
                var message = deadlineExceeded
                    ? (phase === 'finalizing'
                        ? 'Upload outcome is unknown; refresh the listing before retrying.'
                        : 'Upload timed out due to inactivity; refresh the listing before retrying.')
                    : (cancelRequested && phase === 'finalizing'
                        ? 'Upload may have completed; refresh the listing before retrying.'
                        : 'File upload was cancelled; refresh the listing before retrying.');
                settle(new Error(message));
            });
            xhr.send(file);
        });
        return {
            promise: promise,
            cancel: function () {
                cancelRequested = true;
                xhr.abort();
            }
        };
    }

    global.portalFileManagerClient = {
        capabilities: capabilities,
        list: list,
        listAll: listAll,
        readUrl: readUrl,
        play: play,
        mutate: mutate,
        upload: upload
    };
}(window));

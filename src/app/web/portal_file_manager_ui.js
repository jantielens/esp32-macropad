// portal_file_manager_ui.js - Shared paged file manager renderer.
(function (global) {
    'use strict';

    function element(tag, className, text) {
        var node = document.createElement(tag);
        if (className) node.className = className;
        if (text !== undefined) node.textContent = text;
        return node;
    }

    function actionIcon(node, icon, label, alwaysShowLabel) {
        var glyph = element('span', 'portal-icon', icon);
        glyph.setAttribute('aria-hidden', 'true');
        node.append(glyph, element('span', alwaysShowLabel ? '' : 'portal-icon-fallback', label));
        node.title = label;
    }

    function formatBytes(value) {
        if (typeof value !== 'number') return '-';
        var units = ['B', 'KB', 'MB', 'GB'];
        var unit = 0;
        while (value >= 1024 && unit < units.length - 1) {
            value /= 1024;
            unit++;
        }
        return (unit ? value.toFixed(1) : value) + ' ' + units[unit];
    }

    function parentPath(path, root) {
        if (path === root) return root;
        var separator = path.lastIndexOf('/');
        var parent = separator <= 0 ? '/' : path.slice(0, separator);
        return parent.length < root.length ? root : parent;
    }

    async function uploadWithDialog(provider, path, file, title) {
        if (portalOperation.active) throw new Error('Another operation is in progress.');
        var transfer = null;
        var cancelled = false;
        var failure = null;
        var result;
        await portalOperation.run({
            title: title || 'Uploading ' + file.name,
            cancel: function () {
                cancelled = true;
                if (transfer) transfer.cancel();
            }
        }, async function (operation) {
            try {
                if (cancelled) throw new Error('Upload cancelled; refresh before retrying.');
                transfer = global.portalFileManagerClient.upload(provider, path, file, function (loaded, total, finalizing) {
                    if (finalizing) operation.finalizing();
                    else operation.stage('Uploading...', loaded, total);
                });
                result = await transfer.promise;
            } catch (error) {
                failure = error;
                throw error;
            }
        });
        if (failure) throw failure;
        return result;
    }

    function mount(root, provider, onRefresh) {
        var client = global.portalFileManagerClient;
        if (!root || !client) return { refresh: function () {} };

        var currentPath = '';
        var sort = 'name';
        var order = 'asc';
        var cursor = null;
        var generation = 0;
        var controller = null;
        var disposed = false;
        var descriptor = null;
        var operations = null;
        var entries = [];
        var mutating = false;

        root.classList.add('file-manager');
        var toolbar = element('div', 'd-flex flex-wrap gap-2 align-items-center px-3 pt-3 pb-2');
        var navigation = element('div', 'd-flex gap-2', '');
        var up = element('button', 'btn btn-sm btn-outline-secondary d-inline-flex align-items-center');
        up.type = 'button';
        up.setAttribute('aria-label', 'Go to parent folder');
        actionIcon(up, 'arrow_upward', 'Up');
        up.hidden = true;
        navigation.appendChild(up);
        var refreshButton = element('button', 'btn btn-sm btn-outline-secondary d-inline-flex align-items-center');
        refreshButton.type = 'button';
        refreshButton.setAttribute('aria-label', 'Refresh files');
        actionIcon(refreshButton, 'refresh', 'Refresh');
        navigation.appendChild(refreshButton);
        var newFolder = element('button', 'btn btn-sm btn-outline-secondary d-inline-flex align-items-center');
        newFolder.type = 'button';
        actionIcon(newFolder, 'create_new_folder', 'New folder');
        newFolder.hidden = true;
        var fileInput = element('input');
        fileInput.type = 'file';
        fileInput.setAttribute('aria-label', 'File to upload');
        fileInput.hidden = true;
        var uploadButton = element('button', 'btn btn-sm btn-outline-primary d-inline-flex align-items-center gap-1');
        uploadButton.type = 'button';
        actionIcon(uploadButton, 'upload', 'Upload', true);
        uploadButton.hidden = true;

        var idDialog = element('dialog', 'file-manager-id-dialog portal-form');
        idDialog.setAttribute('aria-label', 'Upload file');
        var idForm = element('form');
        var idTitle = element('h2', 'h5', 'Upload file');
        var selectedFile = element('p', 'text-muted small');
        var idLabel = element('label', 'form-label');
        idLabel.appendChild(document.createTextNode('Asset ID'));
        var assetId = element('input', 'form-control form-control-sm');
        assetId.type = 'text';
        assetId.autocomplete = 'off';
        assetId.spellcheck = false;
        idLabel.appendChild(assetId);
        var namingHelp = element('p', 'form-text');
        var idError = element('p', 'text-danger small');
        idError.setAttribute('role', 'alert');
        var idActions = element('div', 'd-flex justify-content-end gap-2');
        var cancelId = element('button', 'btn btn-secondary', 'Cancel');
        cancelId.type = 'button';
        var confirmId = element('button', 'btn btn-primary', 'Upload');
        confirmId.type = 'submit';
        idActions.append(cancelId, confirmId);
        idForm.append(idTitle, selectedFile, idLabel, namingHelp, idError, idActions);
        idDialog.appendChild(idForm);

        var listControls = element('div', 'file-manager-list-controls d-flex flex-wrap justify-content-end align-items-center gap-2 px-3 py-2');
        var sortControls = element('div', 'file-manager-sort d-flex flex-wrap align-items-center gap-2');
        var sortLabel = element('label', 'd-flex align-items-center gap-2 mb-0 small text-muted', 'Sort by');
        var sortSelect = element('select', 'form-select form-select-sm');
        sortSelect.setAttribute('aria-label', 'Sort files by');
        [['name', 'Name'], ['modified', 'Modified']].forEach(function (option) {
            var item = element('option', '', option[1]);
            item.value = option[0];
            sortSelect.appendChild(item);
        });
        sortLabel.appendChild(sortSelect);
        var orderSelect = element('select', 'form-select form-select-sm');
        orderSelect.setAttribute('aria-label', 'Sort direction');
        [['asc', 'Ascending'], ['desc', 'Descending']].forEach(function (option) {
            var item = element('option', '', option[1]);
            item.value = option[0];
            orderSelect.appendChild(item);
        });
        sortControls.append(sortLabel, orderSelect);

        var crumbs = element('nav', 'file-manager-breadcrumb d-flex flex-wrap align-items-center gap-2');
        crumbs.setAttribute('aria-label', 'File location');
        crumbs.hidden = true;
        var warning = element('div', 'alert alert-warning mx-3 mt-3 mb-0', '');
        warning.hidden = true;
        var status = element('div', 'text-muted small');
        status.setAttribute('role', 'status');
        status.setAttribute('aria-live', 'polite');
        var error = element('div', 'alert alert-danger mx-3', '');
        error.hidden = true;

        var tableWrapper = element('div', 'table-responsive');
        var table = element('table', 'table table-hover mb-0 align-middle');
        var head = element('thead');
        var headerRow = element('tr');
        ['Name', 'Size', 'Modified', 'Actions'].forEach(function (label) {
            var th = element('th', '', label);
            if (label === 'Size' || label === 'Modified' || label === 'Actions') th.className = 'text-end';
            headerRow.appendChild(th);
        });
        head.appendChild(headerRow);
        var body = element('tbody');
        table.append(head, body);
        tableWrapper.appendChild(table);
        var more = element('button', 'btn btn-outline-secondary m-3', 'Load more');
        more.type = 'button';
        more.hidden = true;
        toolbar.append(navigation, newFolder, uploadButton, fileInput, crumbs);
        listControls.append(status, sortControls);
        root.replaceChildren(warning, toolbar, error, listControls, tableWrapper, more, idDialog);
        setBusy(true);

        function setBusy(busy) {
            busy = busy || mutating;
            up.hidden = !descriptor || currentPath === descriptor.root ||
                !descriptor.operations.browse_folders;
            up.disabled = busy || !descriptor || currentPath === descriptor.root ||
                !descriptor.operations.browse_folders;
            refreshButton.disabled = busy;
            newFolder.disabled = busy;
            fileInput.disabled = busy;
            uploadButton.disabled = busy;
            sortSelect.disabled = busy || !descriptor;
            orderSelect.disabled = busy || !descriptor;
            more.disabled = busy || !cursor;
            body.querySelectorAll('button').forEach(function (button) { button.disabled = busy; });
        }

        function renderBreadcrumbs() {
            crumbs.replaceChildren();
            var list = element('ol', 'breadcrumb mb-0');
            var rootItem = element('li', 'breadcrumb-item');
            var rootName = provider === 'storage' ? 'Root' : provider.charAt(0).toUpperCase() + provider.slice(1);
            if (currentPath === descriptor.root) {
                rootItem.classList.add('active');
                rootItem.textContent = rootName;
                rootItem.setAttribute('aria-current', 'location');
            } else {
                var rootLink = element('button', 'btn btn-link p-0', rootName);
                rootLink.type = 'button';
                rootLink.addEventListener('click', function () { navigate(descriptor.root); });
                rootItem.appendChild(rootLink);
            }
            list.appendChild(rootItem);
            var relative = currentPath.slice(descriptor.root.length).split('/').filter(Boolean);
            var path = descriptor.root;
            relative.forEach(function (part, index) {
                path = path === '/' ? '/' + part : path + '/' + part;
                var item = element('li', 'breadcrumb-item' + (index === relative.length - 1 ? ' active' : ''));
                if (index === relative.length - 1) {
                    item.textContent = part;
                    item.setAttribute('aria-current', 'location');
                } else {
                    var link = element('button', 'btn btn-link p-0', part);
                    link.type = 'button';
                    var target = path;
                    link.addEventListener('click', function () { navigate(target); });
                    item.appendChild(link);
                }
                list.appendChild(item);
            });
            crumbs.append(element('span', 'text-muted', 'Location:'), list);
            setBusy(false);
        }

        function renderRows() {
            body.replaceChildren();
            if (!entries.length) {
                var empty = element('tr');
                var cell = element('td', 'text-muted p-3', 'This folder is empty.');
                cell.colSpan = 4;
                empty.appendChild(cell);
                body.appendChild(empty);
                return;
            }
            entries.forEach(function (entry) {
                var row = element('tr');
                var nameCell = element('td');
                if (entry.type === 'directory') {
                    var open = element('button', 'btn btn-link p-0 text-start file-manager-folder');
                    open.type = 'button';
                    open.setAttribute('aria-label', 'Open folder ' + entry.name);
                    var folderIcon = element('span', 'portal-icon', 'folder');
                    folderIcon.setAttribute('aria-hidden', 'true');
                    var folderFallback = element('span', 'portal-icon-fallback text-muted small', 'Folder');
                    folderFallback.setAttribute('aria-hidden', 'true');
                    open.append(folderIcon, folderFallback, element('span', 'file-manager-folder-name', entry.name));
                    open.addEventListener('click', function () { navigate(entry.path); });
                    nameCell.appendChild(open);
                } else {
                    nameCell.textContent = entry.name;
                }
                row.appendChild(nameCell);
                row.appendChild(element('td', 'text-end', entry.size_bytes == null ? '-' : formatBytes(entry.size_bytes)));
                row.appendChild(element('td', 'text-end text-muted small',
                    entry.modified_at == null ? '-' : new Date(entry.modified_at * 1000).toLocaleString()));
                var actions = element('td', 'text-end file-manager-actions');
                if (entry.type === 'file' && operations.play) {
                    var play = element('button', 'btn btn-sm btn-outline-secondary file-manager-action');
                    play.type = 'button';
                    play.setAttribute('aria-label', 'Play ' + entry.name + ' on device');
                    actionIcon(play, 'play_arrow', 'Play on device');
                    play.addEventListener('click', async function () {
                        if (mutating || disposed) return;
                        mutating = true;
                        setBusy(true);
                        error.hidden = true;
                        try {
                            await client.play(entry.asset_id);
                            if (!disposed) status.textContent = 'Playing ' + entry.name + ' on device.';
                        } catch (requestError) {
                            if (!disposed) {
                                error.textContent = requestError.message;
                                error.hidden = false;
                            }
                        } finally {
                            mutating = false;
                            if (!disposed) setBusy(false);
                        }
                    });
                    actions.appendChild(play);
                }
                if (entry.type === 'file' && operations.download) {
                    var openLink = element('a', 'btn btn-sm btn-outline-secondary file-manager-action');
                    openLink.href = client.readUrl(provider, entry.path, false);
                    openLink.target = '_blank';
                    openLink.rel = 'noopener';
                    openLink.setAttribute('aria-label', 'Open ' + entry.name);
                    actionIcon(openLink, 'open_in_new', 'Open');
                    var downloadLink = element('a', 'btn btn-sm btn-outline-secondary file-manager-action');
                    downloadLink.href = client.readUrl(provider, entry.path, true);
                    downloadLink.setAttribute('aria-label', 'Download ' + entry.name);
                    actionIcon(downloadLink, 'download', 'Download');
                    actions.append(openLink, downloadLink);
                }
                if ((entry.type === 'file' && operations.delete_file) ||
                    (entry.type === 'directory' && operations.delete_folder)) {
                    var remove = element('button', 'btn btn-sm btn-outline-danger file-manager-action');
                    remove.type = 'button';
                    remove.setAttribute('aria-label', 'Delete ' + entry.name);
                    actionIcon(remove, 'delete', 'Delete');
                    remove.addEventListener('click', function () {
                        var message = entry.type === 'directory'
                            ? 'Delete folder "' + entry.name + '" and all its contents recursively?'
                            : 'Delete file "' + entry.name + '"?';
                        if (global.confirm(message)) {
                            runMutation(entry.type === 'directory' ? 'directory' : 'file', entry.path, 'DELETE');
                        }
                    });
                    actions.appendChild(remove);
                }
                row.appendChild(actions);
                body.appendChild(row);
            });
        }

        async function loadPage(append) {
            if (disposed || !descriptor) return;
            var requestGeneration = ++generation;
            if (!append) {
                cursor = null;
                entries = [];
                more.hidden = true;
                body.replaceChildren();
            }
            if (controller) controller.abort();
            controller = new AbortController();
            error.hidden = true;
            status.textContent = append ? 'Loading more files...' : 'Loading files...';
            setBusy(true);
            try {
                var page = await client.list(provider, currentPath, sort, order, append ? cursor : null, controller.signal);
                if (disposed || requestGeneration !== generation) return;
                if (append) entries = entries.concat(page.entries);
                else entries = page.entries.slice();
                operations = page.operations;
                newFolder.hidden = !operations.create_folder;
                uploadButton.hidden = !operations.upload;
                cursor = page.next_cursor;
                warning.textContent = (page.warnings || []).join(' ');
                warning.hidden = !warning.textContent;
                more.hidden = !cursor;
                renderRows();
                renderBreadcrumbs();
                var fileCount = page.total_files + (page.total_files === 1 ? ' file' : ' files');
                var countLabel = page.total_entries === page.total_files ? 'file' : 'item';
                if (page.total_entries !== 1) countLabel += 's';
                status.textContent = entries.length > page.total_entries
                    ? entries.length + ' items loaded' +
                        (page.total_files ? ' · ' + fileCount + ' currently in this folder.' : '.')
                    : 'Showing ' + entries.length + ' of ' + page.total_entries + ' ' + countLabel +
                        (page.total_files && page.total_entries !== page.total_files
                            ? ' · ' + fileCount + ' in this folder.' : '.');
            } catch (requestError) {
                if (requestError.name !== 'AbortError' && !disposed && requestGeneration === generation) {
                    if (append) {
                        cursor = null;
                        more.hidden = true;
                    }
                    error.textContent = requestError.message;
                    error.hidden = false;
                    status.textContent = 'File listing failed.';
                }
            } finally {
                if (!disposed && requestGeneration === generation) setBusy(false);
            }
        }

        function navigate(path) {
            if (!descriptor || mutating || path === currentPath) return;
            currentPath = path;
            cursor = null;
            entries = [];
            renderBreadcrumbs();
            loadPage(false);
        }

        async function runMutation(resource, path, method) {
            if (disposed || mutating) return;
            mutating = true;
            if (controller) controller.abort();
            controller = new AbortController();
            error.hidden = true;
            status.textContent = method === 'POST' ? 'Creating folder...' : 'Deleting...';
            setBusy(true);
            var failure = null;
            var result = null;
            try {
                result = await client.mutate(provider, resource, path, method, controller.signal);
            } catch (requestError) {
                failure = requestError;
            } finally {
                mutating = false;
                if (!disposed) {
                    await loadPage(false);
                    if (onRefresh) onRefresh();
                    if (failure && failure.name !== 'AbortError') {
                        error.textContent = failure.message;
                        error.hidden = false;
                    } else if (!failure) {
                        status.textContent = (method === 'POST' ? 'Folder created. ' : 'Deleted. ') +
                            status.textContent;
                        if (result && result.warning) {
                            warning.textContent = result.warning;
                            warning.hidden = false;
                        }
                    }
                }
            }
        }

        async function runUpload(file, id) {
            if (disposed || mutating) return;
            mutating = true;
            setBusy(true);
            var failure = null;
            var result = null;
            try {
                var filename = descriptor.naming.mode === 'asset_id'
                    ? id + descriptor.naming.required_extension : file.name;
                var target = (currentPath === '/' ? '/' : currentPath + '/') + filename;
                result = await uploadWithDialog(provider, target, file);
            } catch (requestError) {
                failure = requestError;
            } finally {
                mutating = false;
                fileInput.value = '';
                if (!disposed) {
                    await loadPage(false);
                    if (onRefresh) onRefresh();
                    if (failure) {
                        error.textContent = failure.message;
                        error.hidden = false;
                    } else if (result) {
                        status.textContent = 'File uploaded. ' + status.textContent;
                        if (result.warning) {
                            warning.textContent = result.warning;
                            warning.hidden = false;
                        }
                    }
                }
            }
        }

        up.addEventListener('click', function () { navigate(parentPath(currentPath, descriptor.root)); });
        refreshButton.addEventListener('click', function () {
            if (descriptor) loadPage(false);
            else loadCapabilities();
            if (onRefresh) onRefresh();
        });
        more.addEventListener('click', function () { loadPage(true); });
        uploadButton.addEventListener('click', function () { fileInput.click(); });
        fileInput.addEventListener('change', function () {
            if (!descriptor || !fileInput.files || !fileInput.files.length) return;
            var file = fileInput.files[0];
            if (descriptor.max_upload_bytes !== null && file.size > descriptor.max_upload_bytes) {
                error.textContent = 'File exceeds the upload limit of ' + formatBytes(descriptor.max_upload_bytes) + '.';
                error.hidden = false;
                fileInput.value = '';
                return;
            }
            error.hidden = true;
            if (descriptor.naming.mode !== 'asset_id') {
                runUpload(file);
                return;
            }
            var name = file.name.replace(/\.[^.]+$/, '');
            if (descriptor.naming.pattern.indexOf('A-Z') < 0) name = name.toLowerCase();
            assetId.value = name.replace(/[^a-zA-Z0-9_-]/g, '-').replace(/-+/g, '-')
                .replace(/^-|-$/g, '').slice(0, descriptor.naming.max_name_bytes);
            selectedFile.textContent = file.name;
            idError.textContent = '';
            idDialog.showModal();
            assetId.focus();
        });
        idForm.addEventListener('submit', function (event) {
            event.preventDefault();
            var id = assetId.value.trim();
            if (!id || !new RegExp(descriptor.naming.pattern).test(id)) {
                idError.textContent = 'Enter a valid asset ID. ' + namingHelp.textContent;
                return;
            }
            var file = fileInput.files[0];
            idDialog.close();
            runUpload(file, id);
        });
        cancelId.addEventListener('click', function () { idDialog.close(); });
        idDialog.addEventListener('close', function () { fileInput.value = ''; });
        newFolder.addEventListener('click', function () {
            var name = global.prompt('New folder name:');
            if (name === null) return;
            if (!name || name === '.' || name === '..' || /[\/\\\x00-\x1f\x7f]/.test(name)) {
                error.textContent = 'Enter a valid folder name.';
                error.hidden = false;
                return;
            }
            runMutation('directory', (currentPath === '/' ? '/' : currentPath + '/') + name, 'POST');
        });
        sortSelect.addEventListener('change', function () {
            sort = sortSelect.value;
            loadPage(false);
        });
        orderSelect.addEventListener('change', function () {
            order = orderSelect.value;
            loadPage(false);
        });

        function dispose() {
            if (disposed) return;
            disposed = true;
            generation++;
            if (controller) controller.abort();
            global.removeEventListener('portal-fragment-leave', dispose);
        }
        global.addEventListener('portal-fragment-leave', dispose);

        function loadCapabilities() {
            error.hidden = true;
            status.textContent = 'Loading file manager...';
            setBusy(true);
            return client.capabilities(provider).then(function (value) {
                if (disposed) return;
                descriptor = value;
                assetId.maxLength = value.naming.max_name_bytes;
                if (value.naming.mode === 'asset_id') {
                    namingHelp.textContent = 'Use ' + (value.naming.pattern.indexOf('A-Z') < 0 ? 'lowercase ' : '') +
                        'letters, digits, underscores or hyphens, without ' + value.naming.required_extension + '.';
                }
                crumbs.hidden = !value.operations.browse_folders;
                fileInput.accept = (value.accepted_extensions || []).join(',');
                currentPath = value.root;
                sort = value.default_sort || 'name';
                order = value.default_order || 'asc';
                sortSelect.value = sort;
                orderSelect.value = order;
                renderBreadcrumbs();
                return loadPage(false);
            }).catch(function (requestError) {
                if (disposed) return;
                error.textContent = requestError.message;
                error.hidden = false;
                status.textContent = 'File manager unavailable.';
                setBusy(false);
            });
        }

        loadCapabilities();

        return {
            refresh: function () { return loadPage(false); },
            dispose: dispose
        };
    }

    global.portalFileManagerMount = mount;
    global.portalFileManagerUpload = uploadWithDialog;
}(window));

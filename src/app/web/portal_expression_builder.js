function expressionBuilderEligible(field) {
    if (!field || field.disabled || field.readOnly) return false;
    return field.tagName === 'TEXTAREA' ||
        (field.tagName === 'INPUT' && ['text', 'search', ''].indexOf(field.type || '') >= 0);
}

const EXPRESSION_BUILDER_FUNCTIONS = [
    { label: 'abs(x)', text: 'abs(value)', operand: 'value' },
    { label: 'min(a, b)', text: 'min(value, other)', operand: 'value' },
    { label: 'max(a, b)', text: 'max(value, other)', operand: 'value' },
    { label: 'clamp(x, low, high)', text: 'clamp(\n  value,\n  minimum,\n  maximum\n)', operand: 'value' },
    { label: 'round(x)', text: 'round(value)', operand: 'value' },
    { label: 'floor(x)', text: 'floor(value)', operand: 'value' },
    { label: 'ceil(x)', text: 'ceil(value)', operand: 'value' },
    { label: 'datetime(epoch, format, timezone)', text: 'datetime(value)', operand: 'value' },
    { label: 'duration(value, unit, format)', text: 'duration(value, "ms")', operand: 'value' },
    { label: 'threshold(value, below, boundary, above)', text: 'threshold(value, below, boundary, above)', operand: 'value' },
    { label: 'if / then / else', text: 'value == "expected_value"\n  ? "then_value"\n  : "else_value"', operand: 'value' }
];

const EXPRESSION_BUILDER_PLACEHOLDERS = new Set([
    'value', 'other', 'minimum', 'maximum', 'below', 'boundary', 'above',
    'condition', 'then_value', 'else_value'
]);

function expressionBuilderUnsupported(reason) {
    return {
        supported: false,
        expression: '',
        formatting: { enabled: false, decimals: 1, unit: '' },
        error: reason || 'The existing field value must contain exactly one complete expression to edit it here.'
    };
}

function expressionBuilderEmpty() {
    return {
        supported: true,
        expression: '',
        formatting: { enabled: false, decimals: 1, unit: '' },
        error: ''
    };
}

function expressionBuilderDecodeFormat(format) {
    const match = /^%\.(\d)f(?: (.+))?$/.exec(format);
    if (!match) return null;
    let unit = '';
    const encoded = match[2] || '';
    for (let i = 0; i < encoded.length; i++) {
        if (encoded[i] !== '%') {
            unit += encoded[i];
            continue;
        }
        if (encoded[i + 1] !== '%') return null;
        unit += '%';
        i++;
    }
    const decimals = Number(match[1]);
    try {
        if (bindingBuilderFormat('number', decimals, bindingBuilderUnitSuffix(unit)) !== format) return null;
    } catch (_) {
        return null;
    }
    return { enabled: true, decimals, unit };
}

function expressionBuilderLoad(value, validationOptions = {}) {
    const text = String(value == null ? '' : value);
    const formatting = { enabled: false, decimals: 1, unit: '' };
    if (!text.trim()) return expressionBuilderEmpty();
    const tokens = bindingTokenize(text);
    if (!tokens.length) return expressionBuilderEmpty();
    if (tokens.length === 1 && tokens[0].raw === text.trim() &&
        !tokens[0].unclosed && tokens[0].scheme.toLowerCase() !== 'expr') {
        return expressionBuilderEmpty();
    }
    const expressions = tokens.filter(token => token.scheme.toLowerCase() === 'expr');
    if (expressions.length !== 1 || tokens.some(token => token.unclosed)) {
        return expressionBuilderUnsupported();
    }
    const token = expressions[0];
    const outer = bindingSplitFallback(token.params);
    if (outer.fallback !== null) return expressionBuilderUnsupported('Fallbacks are not supported by this editor.');
    const parts = bindingSplitParams(outer.params);
    if (parts.length > 2) return expressionBuilderUnsupported('This editor supports only one numeric format parameter.');
    if (parts.length === 2) {
        const restored = expressionBuilderDecodeFormat(parts[1]);
        if (!restored) return expressionBuilderUnsupported('This numeric format is not supported by this editor.');
        Object.assign(formatting, restored);
    }
    if (validationOptions.isWidgetBinding && formatting.enabled) {
        return expressionBuilderUnsupported('Widget data bindings cannot use numeric formatting.');
    }
    return {
        supported: true, expression: parts[0], formatting, error: '',
        prefix: text.slice(0, token.start), suffix: text.slice(token.end)
    };
}

function expressionBuilderFoldWhitespace(expression) {
    let result = '';
    let quote = false;
    let depth = 0;
    for (let i = 0; i < expression.length; i++) {
        const character = expression[i];
        if (character === '"' && !_bindingCharIsEscaped(expression, i)) quote = !quote;
        if (depth > 0) {
            result += character;
            if (!quote && character === '[') depth++;
            else if (!quote && character === ']') depth--;
        } else if (quote) {
            result += character;
        } else if (character === '[') {
            depth = 1;
            result += character;
        } else if (/\s/.test(character)) {
            if (result && result[result.length - 1] !== ' ') result += ' ';
        } else {
            result += character;
        }
    }
    return result.trim();
}

function expressionBuilderFindPlaceholder(expression) {
    let quote = false;
    let depth = 0;
    for (let i = 0; i < expression.length;) {
        const character = expression[i];
        if (character === '"' && !_bindingCharIsEscaped(expression, i)) quote = !quote;
        if (quote || depth > 0) {
            if (!quote && character === '[') depth++;
            else if (!quote && character === ']') depth--;
            i++;
            continue;
        }
        if (character === '[') {
            depth = 1;
            i++;
            continue;
        }
        if (/[A-Za-z_]/.test(character)) {
            let end = i + 1;
            while (end < expression.length && /[A-Za-z0-9_]/.test(expression[end])) end++;
            const identifier = expression.slice(i, end);
            if (EXPRESSION_BUILDER_PLACEHOLDERS.has(identifier)) return identifier;
            i = end;
            continue;
        }
        i++;
    }
    return '';
}

function expressionBuilderGenerate(expression, formatting = {}, byteLimit = 191, validationOptions = {}, surrounding = {}) {
    const body = expressionBuilderFoldWhitespace(String(expression == null ? '' : expression));
    if (!body) return { valid: false, binding: '', bytes: 0, body, error: '' };
    const placeholder = expressionBuilderFindPlaceholder(body);
    let format = '';
    try {
        if (formatting.enabled) {
            format = bindingBuilderFormat('number', Number(formatting.decimals),
                bindingBuilderUnitSuffix(String(formatting.unit || '')));
        }
    } catch (error) {
        const decimals = Number(formatting.decimals);
        return { valid: false, binding: '', bytes: 0, body, error: error.message,
            errorField: !Number.isInteger(decimals) || decimals < 0 || decimals > 6 ? 'decimals' : 'unit' };
    }
    const binding = '[expr:' + body + (format ? ';' + format : '') + ']';
    const fieldValue = (surrounding.prefix || '') + binding + (surrounding.suffix || '');
    const bytes = new TextEncoder().encode(fieldValue).length;
    const result = { binding, fieldValue, bytes, body };
    if (placeholder) return { ...result, valid: false, error: 'Replace the unfinished "' + placeholder + '" operand.' };
    if (bytes > byteLimit) {
        return { ...result, valid: false, error: 'The resulting field value exceeds ' + byteLimit + ' UTF-8 bytes.' };
    }
    if (validationOptions.isWidgetBinding && format) {
        return { ...result, valid: false, error: 'Widget data bindings must not include a format parameter.' };
    }
    const validation = validateBinding(fieldValue, validationOptions);
    if (!validation.valid) {
        return { ...result, valid: false, error: validation.errors[0].message };
    }
    return { ...result, valid: true, error: '' };
}

function expressionBuilderSnippet(name) {
    const snippet = EXPRESSION_BUILDER_FUNCTIONS.find(item => item.label === name);
    if (!snippet) return null;
    const start = snippet.text.indexOf(snippet.operand);
    return { text: snippet.text, selectionStart: start, selectionEnd: start + snippet.operand.length };
}

let expressionBuilderSession = null;

function expressionBuilderDialogHTML() {
    const functions = EXPRESSION_BUILDER_FUNCTIONS.map(item =>
        '<option value="' + _bhEsc(item.label) + '">' + _bhEsc(item.label) + '</option>').join('');
    return `<header class="binding-dialog-header"><div class="be-title"><h2 id="expression-builder-title">Binding editor</h2><span data-editor-target></span></div>
        <button type="button" class="binding-dialog-close" data-expression-close aria-label="Close Binding editor">
            <svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true" focusable="false">
                <path d="M4 4l8 8M12 4l-8 8" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round"/>
            </svg>
        </button></header>
        <div class="pad-button-builder-body be-layout">
          <div class="be-workspace">
            <section data-editor-picker hidden>
                <div class="be-section-heading"><h3 tabindex="-1" data-editor-picker-heading>Choose a value</h3>
                    <button type="button" class="binding-docs-link" data-editor-picker-back>Back to draft</button></div>
                <div data-editor-picker-root></div>
            </section>
            <section data-editor-simple hidden>
                <div class="be-section-heading"><h3 data-editor-source-name></h3>
                    <button type="button" class="binding-docs-link" data-editor-change>Change source</button></div>
                <code class="be-source-id" data-editor-source-id></code>
                <div class="be-source-details"><span data-editor-source-status role="status"></span>
                    <button type="button" class="binding-docs-link" data-editor-source-retry hidden>Retry details</button></div>
                <details class="be-path-options" data-editor-path-options>
                    <summary>Attribute or path</summary>
                    <div id="binding-editor-paths" class="be-value-list" role="group" aria-label="Available values"></div>
                    <p class="binding-builder-note" data-editor-path-note hidden></p>
                    <details class="be-custom-path" data-editor-custom-path>
                        <summary>Custom path</summary>
                        <label class="be-path" for="binding-editor-path">Value / attribute path
                            <input id="binding-editor-path" class="form-control" placeholder="State (default)" aria-describedby="binding-editor-path-error">
                            <span class="be-field-error" id="binding-editor-path-error" role="alert"></span>
                        </label>
                    </details>
                </details>
                <div class="be-simple-format" data-editor-simple-format></div>
            </section>
            <section data-editor-code hidden>
              <div class="be-section-heading"><label for="expression-builder-input" data-editor-input-label>Expression</label>
                <button type="button" class="binding-docs-link" data-expression-reference>Binding reference</button></div>
              <div class="expression-builder-tools">
                <select class="form-select expression-builder-function" data-expression-function aria-label="Insert function">
                    <option value="" selected>Insert function</option>${functions}
                </select>
                <button type="button" class="btn btn-secondary" data-expression-binding data-expression-insert>Insert value</button>
                <button type="button" class="btn btn-secondary" data-expression-color data-expression-insert>Insert color</button>
              </div>
            <textarea class="form-control expression-builder-input" id="expression-builder-input" rows="7" spellcheck="false" aria-describedby="expression-builder-input-error"></textarea>
            <div class="be-field-error" id="expression-builder-input-error" role="alert"></div>
            <div class="expression-builder-format-row" data-editor-expression-format>
                <label class="expression-builder-format-toggle" for="expression-builder-format">
                    <input type="checkbox" id="expression-builder-format" data-expression-format aria-controls="expression-builder-format-controls">
                    Numeric formatting
                </label>
                <div class="expression-builder-format-controls" id="expression-builder-format-controls" hidden>
                    <label class="expression-builder-format-control" for="expression-builder-decimals">Decimals
                        <select class="form-select" id="expression-builder-decimals" data-expression-decimals aria-describedby="expression-builder-format-error expression-builder-format-hint" disabled>
                            <option>0</option><option selected>1</option><option>2</option><option>3</option>
                            <option>4</option><option>5</option><option>6</option>
                        </select>
                    </label>
                    <label class="expression-builder-format-control" for="expression-builder-unit">Unit suffix
                        <input class="form-control" type="text" id="expression-builder-unit" maxlength="60" data-expression-unit aria-describedby="expression-builder-format-error expression-builder-format-hint" disabled>
                    </label>
                    <div class="be-field-feedback">
                        <span class="be-field-error" id="expression-builder-format-error" role="alert"></span>
                        <small class="expression-builder-format-hint" id="expression-builder-format-hint">Conditional units: return a number to show the formatted value and unit, or <code>""</code> to show nothing.</small>
                    </div>
                </div>
            </div>
            </section>
            <div class="be-advanced" data-editor-advanced>
              <details class="be-logic" data-editor-logic>
                <summary data-editor-logic-label>Add logic...</summary>
                <div class="be-starters">
                    <button type="button" data-editor-starter="calculate">Calculation <small>Convert or combine values</small></button>
                    <button type="button" data-editor-starter="condition">If / then / else <small>Choose between two results</small></button>
                    <button type="button" data-editor-starter="threshold">Thresholds <small>Choose text or colors by range</small></button>
                </div>
              </details>
              <button type="button" class="binding-docs-link" data-editor-syntax>Edit syntax</button>
            </div>
          </div>
          <aside class="be-inspector">
            <section class="expression-builder-generated" data-expression-field-section aria-label="Field value">
                <div class="be-section-heading"><span class="be-step">Field value</span></div>
                <pre><code data-expression-field-output></code></pre>
                <div id="expression-builder-error" class="expression-builder-validation" data-expression-error role="alert"></div>
                <span class="expression-builder-bytes" data-expression-bytes>0 / 191 bytes</span>
            </section>
            <section class="expression-builder-result" data-expression-result-section aria-label="Test result">
                <div class="be-section-heading"><span class="be-step" data-editor-result-label>Test result</span>
                    <button type="button" class="btn btn-secondary btn-sm be-test-refresh" data-editor-test title="Test on device" aria-label="Test on device">
                        <span class="material-symbols-outlined" aria-hidden="true">refresh</span>
                    </button></div>
                <div class="expression-builder-result-value">
                    <span class="expression-builder-result-swatch" data-expression-result-swatch aria-hidden="true" hidden></span>
                    <output data-expression-result aria-live="polite"></output>
                </div>
                <p class="be-test-status" data-editor-test-status role="status"></p>
            </section>
          </aside>
            <input type="text" data-expression-color-staging maxlength="191" data-allow-bindings="false" hidden tabindex="-1" aria-hidden="true">
        </div>
        <footer><button type="button" class="binding-docs-link" data-editor-reset>Start over</button><div>
            <button type="button" class="btn btn-secondary" data-expression-cancel>Cancel</button>
            <button type="button" class="btn btn-primary" data-expression-apply disabled>Apply</button>
        </div></footer>`;
}

function expressionBuilderCaptureSelection(session) {
    const input = session.input;
    if (typeof input.selectionStart === 'number') {
        session.selection = { start: input.selectionStart, end: input.selectionEnd };
    }
}

function expressionBuilderInsertSnippet(session, snippet) {
    session.untouched = false;
    const range = session.selection || { start: session.input.selectionStart, end: session.input.selectionEnd };
    const value = session.input.value;
    session.input.value = value.slice(0, range.start) + snippet.text + value.slice(range.end);
    const start = range.start + snippet.selectionStart;
    session.input.focus();
    session.input.setSelectionRange(start, range.start + snippet.selectionEnd);
    expressionBuilderCaptureSelection(session);
    expressionBuilderRender(session);
}

function expressionBuilderRender(session) {
    const formatToggle = session.dialog.querySelector('[data-expression-format]');
    const validationOptions = bindingValidationOptions.get(session.target) || {};
    const rawOnly = validationOptions.isWidgetBinding === true;
    const byteLimit = session.target.maxLength > 0 ? session.target.maxLength : 191;
    for (const mode of ['simple', 'code']) {
        session.dialog.querySelector('[data-editor-' + mode + ']').hidden = !!session.pickerSession ||
            (mode === 'code' ? !['expression', 'syntax'].includes(session.mode) : session.mode !== mode);
    }
    session.dialog.querySelector('[data-editor-picker]').hidden = !session.pickerSession;
    session.dialog.querySelector('[data-editor-picker-back]').hidden = session.mode === 'welcome';
    session.dialog.querySelector('[data-editor-expression-format]').hidden = session.mode !== 'expression';
    session.dialog.querySelector('[data-expression-function]').hidden = session.mode !== 'expression';
    session.dialog.querySelector('[data-editor-input-label]').textContent =
        session.mode === 'syntax' ? 'Complete field value' : 'Expression';
    session.input.placeholder = session.mode === 'syntax'
        ? 'Text, bindings, or expressions' : 'Enter a calculation or insert a value';
    session.dialog.querySelector('[data-editor-logic]').hidden = session.mode === 'syntax' ||
        (!!session.pickerSession && session.mode !== 'welcome');
    session.dialog.querySelector('[data-editor-logic-label]').textContent =
        session.mode === 'expression' ? 'Expression templates' : 'Add logic...';
    const syntaxButton = session.dialog.querySelector('[data-editor-syntax]');
    syntaxButton.textContent = session.mode === 'syntax' ? 'Back to guided editing' : 'Edit syntax';
    const enabled = formatToggle.checked && !rawOnly;
    formatToggle.disabled = rawOnly;
    const decimals = session.dialog.querySelector('[data-expression-decimals]');
    const unit = session.dialog.querySelector('[data-expression-unit]');
    session.dialog.querySelector('#expression-builder-format-controls').hidden = !enabled;
    decimals.disabled = unit.disabled = !enabled;
    let result = session.mode === 'expression'
        ? expressionBuilderGenerate(session.input.value, {
            enabled, decimals: decimals.value, unit: unit.value
        }, byteLimit, validationOptions, session)
        : bindingEditorValidate(session.mode === 'syntax' ? session.input.value : session.draft, byteLimit, validationOptions);
    // Keep an untouched draft byte-for-byte, including whitespace and unfamiliar syntax.
    if (session.untouched) result = bindingEditorValidate(session.draft, byteLimit, validationOptions);
    if (session.draftError) result = { ...result, valid: false, error: session.draftError,
        errorField: session.draftErrorField };
    if (session.guardError) {
        result.valid = false;
        result.error = session.guardError;
    }
    const guided = session.mode === 'syntax' ? bindingEditorParseDraft(session.input.value, validationOptions) : null;
    syntaxButton.disabled = session.mode === 'syntax'
        ? !guided || (!result.valid && guided.mode !== 'welcome') || !!session.pickerSession
        : !!session.draftError || (session.mode === 'expression' && !result.fieldValue);
    syntaxButton.title = session.mode === 'syntax' && !guided
        ? 'This field uses syntax that cannot be represented by the guided controls.' : '';
    session.dialog.querySelector('.be-inspector').hidden = !result.fieldValue && !result.error;
    session.dialog.querySelector('[data-expression-field-output]').textContent =
        result.fieldValue || '';
    const error = session.dialog.querySelector('[data-expression-error]');
    const inlineError = bindingEditorRenderErrors(session, result);
    error.textContent = inlineError ? '' : result.error || '';
    error.style.visibility = result.error && !inlineError ? 'visible' : 'hidden';
    session.dialog.querySelector('[data-expression-bytes]').textContent = result.bytes + ' / ' + byteLimit + ' bytes';
    session.dialog.querySelector('[data-expression-apply]').disabled = !result.valid || !!session.pickerSession;
    session.result = result;
    if (session.autoTestBinding && (!result.valid || result.fieldValue !== session.autoTestBinding || session.pickerSession)) {
        bindingEditorCancelAutoTest(session);
    }
    session.dialog.querySelector('[data-editor-test]').disabled = !result.valid || !!session.previewController ||
        !!session.pickerSession;
    const status = session.dialog.querySelector('[data-editor-test-status]');
    if (session.autoTestBinding) {
        status.textContent = 'Test queued...';
        status.dataset.state = '';
    } else if ((session.sampledDraft ?? session.testedDraft) !== undefined &&
        (session.sampledDraft ?? session.testedDraft) !== result.fieldValue) {
        status.textContent = 'Draft changed. Test again to update this result.';
        status.dataset.state = 'stale';
    } else {
        status.textContent = session.testStatus || '';
        status.dataset.state = '';
    }
}

function bindingEditorValidate(value, byteLimit, options = {}) {
    const fieldValue = String(value || '');
    const bytes = new TextEncoder().encode(fieldValue).length;
    const validation = validateBinding(fieldValue, options);
    const error = bytes > byteLimit ? 'The field value exceeds ' + byteLimit + ' UTF-8 bytes.' :
        !validation.valid ? validation.errors[0].message : '';
    return { fieldValue, binding: fieldValue, bytes, valid: !!fieldValue.trim() && !error, error };
}

function bindingEditorRenderErrors(session, result) {
    const root = session.dialog;
    root.querySelectorAll('.be-field-error').forEach(node => { node.textContent = ''; });
    root.querySelectorAll('[aria-invalid]').forEach(node => node.removeAttribute('aria-invalid'));
    if (!result.error || session.guardError || session.pickerSession) return false;
    const field = result.errorField || (session.mode === 'simple' ? 'format' : 'input');
    let control;
    let error;
    if (session.mode === 'simple') {
        control = field === 'path' ? '#binding-editor-path' : '#binding-editor-format-' + field;
        const group = ['path', 'fallback'].includes(field) ? field : 'format';
        error = group === 'path' ? '#binding-editor-path-error' : '#binding-editor-format-' + group + '-error';
    } else {
        control = '#expression-builder-' + field;
        error = field === 'input' ? '#expression-builder-input-error' : '#expression-builder-format-error';
    }
    const message = root.querySelector(error);
    if (!message) return false;
    message.textContent = result.error;
    root.querySelector(control)?.setAttribute('aria-invalid', 'true');
    if (field === 'fallback') root.querySelector('[data-editor-simple-format] details').open = true;
    return true;
}

function expressionBuilderPreviewSet(session, state, value) {
    const output = session.dialog.querySelector('[data-expression-result]');
    const swatch = session.dialog.querySelector('[data-expression-result-swatch]');
    output.dataset.state = state;
    const label = state === 'sample' ? 'Lookup sample' : 'Test result';
    session.dialog.querySelector('[data-editor-result-label]').textContent = label;
    session.dialog.querySelector('[data-expression-result-section]').setAttribute('aria-label', label);
    if (state !== 'sample') delete session.sampledDraft;
    output.textContent = value === undefined
        ? ({ empty: 'Not tested',
            resolving: 'Testing...', unavailable: 'Value unavailable.', failed: 'Device test failed.' }[state] || '')
        : value === '' ? '(empty)' : String(value);
    swatch.hidden = true;
    swatch.style.backgroundColor = '';
    if (['resolved', 'sample'].includes(state) && typeof value === 'string' && /^#[0-9a-f]{3}(?:[0-9a-f]{3})?$/i.test(value.trim())) {
        const color = padColorNormalizeLiteral(value);
        if (color) {
            swatch.hidden = false;
            swatch.style.backgroundColor = color;
        }
    }
}

function expressionBuilderPreviewCancel(session) {
    if (session.previewController) session.previewController.abort();
    session.previewController = null;
}

function expressionBuilderPreviewDispose(session) {
    bindingEditorCancelAutoTest(session);
    expressionBuilderPreviewCancel(session);
    session.previewGeneration++;
    session.previewBinding = '';
}

function bindingEditorCancelAutoTest(session) {
    clearTimeout(session.autoTestTimer);
    session.autoTestTimer = null;
    session.autoTestBinding = '';
}

function bindingEditorQueueTest(session) {
    bindingEditorCancelAutoTest(session);
    expressionBuilderRender(session);
    if (!session.result.valid || session.pickerSession) return;
    if (bindingEditorPreviewLookup(session)) return;
    if (session.testedDraft === session.result.fieldValue) return;
    session.autoTestBinding = session.result.fieldValue;
    session.autoTestTimer = setTimeout(() => {
        session.autoTestTimer = null;
        return bindingEditorRunQueuedTest(session);
    }, 300);
    expressionBuilderRender(session);
}

function bindingEditorPreviewLookup(session) {
    const simple = session.simple;
    if (session.mode !== 'simple' || simple?.scheme.name !== 'ha' || !simple.valueCandidate) return false;
    expressionBuilderPreviewCancel(session);
    ++session.previewGeneration;
    const candidate = simple.valueCandidate;
    const rawOnly = bindingValidationOptions.get(session.target)?.isWidgetBinding === true;
    try {
        const sample = bindingSourceSample(candidate, simple.selection, rawOnly);
        expressionBuilderPreviewSet(session, 'sample',
            sample == null ? 'No lookup sample.' : simple.prefix + sample + simple.suffix);
        session.sampledDraft = session.result.fieldValue;
        session.testStatus = (candidate.acquisitionState === 'unavailable'
            ? 'No available lookup sample; showing the fallback. ' : '') +
            (candidate.sampleTruncated ? 'Lookup sample is truncated. ' : '') +
            'From entity lookup, not a live device test. Use refresh for a live value.';
    } catch (error) {
        expressionBuilderPreviewSet(session, 'failed');
        session.testStatus = 'Could not format the lookup sample: ' + error.message;
    }
    expressionBuilderRender(session);
    return true;
}

function bindingEditorRunQueuedTest(session) {
    if (session.autoTestTimer || session.previewController || !session.autoTestBinding) return;
    const binding = session.autoTestBinding;
    bindingEditorCancelAutoTest(session);
    if (expressionBuilderSession !== session || !session.dialog.isConnected || !session.target.isConnected ||
        !expressionBuilderContextMatches(session) || session.pickerSession || !session.result.valid ||
        session.result.fieldValue !== binding || session.testedDraft === binding) return;
    return expressionBuilderTest(session);
}

function expressionBuilderPreviewIsCurrent(session, generation, binding) {
    return expressionBuilderSession === session && session.previewGeneration === generation &&
        session.previewBinding === binding && session.result?.valid === true &&
        session.result.fieldValue === binding && session.dialog.isConnected && session.target.isConnected &&
        expressionBuilderContextMatches(session);
}

async function expressionBuilderTest(session) {
    if (session.previewController) return;
    bindingEditorCancelAutoTest(session);
    expressionBuilderRender(session);
    const result = session.result;
    if (!result.valid || session.pickerSession) return;
    const generation = ++session.previewGeneration;
    session.previewBinding = result.binding;
    const page = session.context ? session.context.page :
        typeof padState !== 'undefined' ? padState.page : null;
    const binding = result.fieldValue;
    session.testedDraft = result.fieldValue;
    session.testStatus = '';
    expressionBuilderPreviewSet(session, 'resolving');
    const controller = new AbortController();
    session.previewController = controller;
    expressionBuilderRender(session);
    const timeout = setTimeout(() => controller.abort(), 15000);
    try {
        const response = await fetch('/api/pad/resolve', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ ...(page == null ? {} : { screen: 'pad_' + page }), bindings: [binding] }),
            signal: controller.signal
        });
        if (!response?.ok) throw new Error('Device test failed (HTTP ' + response?.status + ').');
        const payload = await response.json();
        if (!expressionBuilderPreviewIsCurrent(session, generation, binding)) return;
        if (!payload || !Array.isArray(payload.resolved) || payload.resolved.length !== 1)
            throw new Error('Malformed test response.');
        const entry = payload.resolved[0];
        if (!entry || (entry.input !== undefined && entry.input !== binding) ||
            (entry.binding !== undefined && entry.binding !== binding))
            throw new Error('Mismatched test response.');
        if (!Object.prototype.hasOwnProperty.call(entry, 'value')) throw new Error('Missing test value.');
        if (entry.value == null || entry.value === '---') {
            expressionBuilderPreviewSet(session, 'unavailable');
            session.testStatus = 'The source may be starting or unavailable. Test again when it is ready.';
            return;
        }
        if (!['string', 'number', 'boolean'].includes(typeof entry.value)) {
            throw new Error('Malformed test value.');
        }
        if (typeof entry.value === 'string' && entry.value.startsWith('ERR:')) {
            expressionBuilderPreviewSet(session, 'failed', entry.value);
            session.testStatus = 'The device could not evaluate this binding. Check its syntax and source values.';
            return;
        }
        expressionBuilderPreviewSet(session, 'resolved', entry.value);
        session.testStatus = '';
    } catch (error) {
        if (expressionBuilderPreviewIsCurrent(session, generation, binding)) {
            expressionBuilderPreviewSet(session, 'failed');
            session.testStatus = error.name === 'AbortError' ? 'Device test timed out. Try again.' : error.message;
        }
    } finally {
        clearTimeout(timeout);
        if (session.previewController === controller) session.previewController = null;
        if (expressionBuilderSession === session) {
            expressionBuilderRender(session);
            bindingEditorRunQueuedTest(session);
        }
    }
}

function expressionBuilderCaptureContext() {
    if (typeof padState === 'undefined') return null;
    const context = {
        page: padState.page, layer: padState.selectedLayer,
        col: padState.editCol, row: padState.editRow, button: null
    };
    if (typeof padFindButton === 'function') context.button = padFindButton(context.col, context.row) || null;
    return context;
}

function expressionBuilderContextMatches(session) {
    const context = session.context;
    if (!context) return session.target.isConnected;
    if (typeof padState === 'undefined' || padState.page !== context.page ||
        padState.selectedLayer !== context.layer || padState.editCol !== context.col || padState.editRow !== context.row) return false;
    return typeof padFindButton !== 'function' || (padFindButton(context.col, context.row) || null) === context.button;
}

function expressionBuilderOpenBindingPicker(session) {
    if (!session.target.isConnected || !expressionBuilderContextMatches(session)) {
        expressionBuilderClose();
        return;
    }
    bindingEditorStopSourceLookup(session);
    expressionBuilderCaptureSelection(session);
    const root = session.dialog.querySelector('[data-editor-picker-root]');
    root.innerHTML = bindingSourcePickerHTML();
    const picker = {
        dialog: root, page: session.context?.page, bindingOnly: true,
        rawOnly: true, controller: null, timer: null,
        onCandidate(candidate) {
            bindingEditorClosePicker(session);
            if (session.mode === 'expression' || session.mode === 'syntax') {
                const token = padButtonBuilderProvider(candidate).buildBinding(candidate, { mode: 'raw', format: '', fallback: '',
                    isWidgetBinding: bindingValidationOptions.get(session.target)?.isWidgetBinding === true });
                expressionBuilderInsertText(session, token);
            } else {
                bindingEditorSelectSource(session, candidate);
                session.dialog.querySelector('[data-editor-change]').focus();
            }
            bindingEditorQueueTest(session);
        }
    };
    session.pickerSession = picker;
    picker.dispose = bindingSourcePickerMount(picker);
    expressionBuilderRender(session);
    padButtonBuilderLoadConfig(picker);
}

function bindingEditorClosePicker(session) {
    session.pickerSession?.dispose();
    session.pickerSession = null;
    session.dialog.querySelector('[data-editor-picker-root]').replaceChildren();
    expressionBuilderRender(session);
}

function bindingEditorReset(session) {
    if (session.pickerSession) bindingEditorClosePicker(session);
    expressionBuilderPreviewDispose(session);
    delete session.testedDraft;
    session.testStatus = '';
    session.untouched = false;
    session.selection = { start: 0, end: 0 };
    session.dialog.querySelector('[data-expression-format]').checked = false;
    const decimals = session.dialog.querySelector('[data-expression-decimals]');
    decimals.value = '1';
    session.dialog.querySelector('[data-expression-unit]').value = '';
    session.colorInput.value = '';
    bindingEditorLoadDraft(session, '');
    expressionBuilderPreviewSet(session, 'empty');
    expressionBuilderRender(session);
    decimals.dispatchEvent(new Event('change', { bubbles: true }));
    session.dialog.querySelector('.be-workspace').scrollTop = 0;
    session.dialog.querySelector('.be-layout').scrollTop = 0;
    session.dialog.querySelector('[data-editor-logic]').open = false;
    expressionBuilderOpenBindingPicker(session);
    session.dialog.querySelector('[data-editor-picker-heading]').focus();
}

function bindingEditorParseDraft(value, validationOptions = {}) {
    if (!value.trim()) return { mode: 'welcome' };
    const tokens = bindingTokenize(value);
    const single = tokens.length === 1 && tokens[0].raw === value.trim() && !tokens[0].unclosed;
    const token = tokens[0];
    if (!single) return null;
    if (token.scheme === 'expr') {
        const loaded = expressionBuilderLoad(value, validationOptions);
        return loaded.supported ? { mode: 'expression', loaded } : null;
    } else {
        const scheme = _bindingGetScheme(token.scheme);
        const outer = bindingSplitFallback(token.params);
        const params = bindingSplitParams(outer.params);
        const format = scheme?.format_param >= 0 ? params[scheme.format_param] || '' : '';
        const metadata = (scheme?.authoring?.keys || []).find(item =>
            bindingHelpKeyMatches(item.key, params[0] || ''));
        const numeric = format ? expressionBuilderDecodeFormat(format) : null;
        const text = format.startsWith('%s') ? expressionBuilderDecodeFormat(format.replace(/^%s/, '%.1f')) : null;
        const restored = numeric ? { ...numeric, mode: 'number' } :
            text ? { ...text, mode: 'text' } :
            format && metadata?.integer_format === format ? { mode: 'integer', decimals: 0, unit: '' } : null;
        // Unfamiliar formats stay in exact syntax editing instead of being normalized.
        if (scheme && (!format || restored)) {
            return { mode: 'simple', simple: { scheme, params, metadata,
                prefix: value.slice(0, token.start), suffix: value.slice(token.end),
                selection: { mode: restored?.mode || 'raw', decimals: restored?.decimals ?? 1,
                    unit: restored?.unit || '', fallback: outer.fallback || '' } } };
        }
    }
    return null;
}

function bindingEditorLoadDraft(session, value, candidate) {
    bindingEditorStopSourceLookup(session);
    session.draft = value;
    session.draftError = '';
    session.draftErrorField = '';
    session.simple = null;
    session.prefix = session.suffix = '';
    session.input.value = value;
    const parsed = bindingEditorParseDraft(value, bindingValidationOptions.get(session.target) || {});
    session.mode = parsed?.mode || (!value.trim() ? 'welcome' : 'syntax');
    session.dialog.querySelector('[data-editor-source-status]').textContent = '';
    session.dialog.querySelector('[data-editor-source-retry]').hidden = true;
    if (parsed?.mode === 'expression') {
        const loaded = parsed.loaded;
        session.input.value = loaded.expression;
        session.prefix = loaded.prefix || '';
        session.suffix = loaded.suffix || '';
        session.dialog.querySelector('[data-expression-format]').checked = loaded.formatting.enabled;
        session.dialog.querySelector('[data-expression-decimals]').value = loaded.formatting.decimals;
        session.dialog.querySelector('[data-expression-unit]').value = loaded.formatting.unit;
    } else if (parsed?.mode === 'simple') {
        session.simple = parsed.simple;
        const { scheme, params } = session.simple;
        session.sourceCandidates ||= new Map();
        const key = scheme.name + ':' + params[0];
        candidate ||= session.sourceCandidates.get(key);
        const path = session.dialog.querySelector('#binding-editor-path');
        session.simple.pathIndex = ['ha', 'mqtt', 'ext'].includes(scheme.name) ? 1 : -1;
        const pathOptions = session.dialog.querySelector('[data-editor-path-options]');
        pathOptions.hidden = session.simple.pathIndex < 0;
        pathOptions.open = session.simple.pathIndex >= 0;
        path.maxLength = scheme.name === 'ext' ? 47 : 127;
        path.placeholder = scheme.name === 'ha' ? 'State (default)' :
            scheme.name === 'ext' ? 'JSON root (default)' : 'Payload (default)';
        path.value = params[1] || '';
        session.simple.valuePath = path.value;
        bindingEditorSetSourceMetadata(session, candidate);
        bindingEditorRenderFormat(session);
    }
}

function bindingEditorRenderFormat(session) {
    const { scheme, metadata, selection, valueCandidate } = session.simple;
    const rawOnly = bindingValidationOptions.get(session.target)?.isWidgetBinding === true ||
        scheme.format_param < 0;
    const modes = rawOnly ? ['raw'] : [...new Set([
        ...(valueCandidate?.formatModes || metadata?.formats || ['raw', 'number', 'text']),
        selection.mode
    ])];
    const labels = { raw: 'As received', number: 'Number', integer: 'Whole number', text: 'Text' };
    session.dialog.querySelector('[data-editor-simple-format]').innerHTML = bindingBuilderFormatControlsHTML({
        idPrefix: 'binding-editor-format', dataPrefix: 'editor', inlineValidation: true,
        ...selection,
        formatModes: modes.map(mode => [mode, labels[mode]])
    });
    for (const [key, value] of Object.entries(selection)) {
        session.dialog.querySelector('#binding-editor-format-' + key).value = value;
    }
    session.simple.formatModes = modes;
    session.dialog.querySelector('[data-editor-number]').hidden = selection.mode !== 'number' || rawOnly;
    session.dialog.querySelectorAll('[data-editor-formatted]').forEach(node => {
        node.hidden = rawOnly || selection.mode === 'raw';
    });
    session.dialog.querySelector('[data-editor-raw-note]').hidden = true;
    session.dialog.querySelector('[data-editor-format-choice]').hidden =
        modes.length === 1 && modes[0] === 'raw';
    session.dialog.querySelector('[data-editor-simple-format] details').open = !!selection.fallback;
}

function bindingEditorRenderPaths(session) {
    const { candidate, valuePath, scheme } = session.simple;
    session.dialog.querySelector('#binding-editor-paths').innerHTML = (candidate?.fields || [])
        .map(field => '<button type="button" data-editor-value-path="' + _bhEsc(field.path) +
            '" aria-pressed="' + (field.path === valuePath || (!field.path && ['.', 'state'].includes(valuePath))) +
            '"><span>' + _bhEsc(field.displayName) + '</span><small>' +
            _bhEsc(field.sample ?? '') + '</small></button>').join('');
    const note = session.dialog.querySelector('[data-editor-path-note]');
    note.hidden = !candidate?.reference.detail?.more;
    note.textContent = note.hidden ? '' : 'Some values are omitted. Enter a custom path for other attributes.';
    session.dialog.querySelector('[data-editor-custom-path]').open = !!valuePath &&
        !(scheme.name === 'ha' && ['.', 'state'].includes(valuePath)) &&
        !candidate?.fields?.some(field => field.path === valuePath);
}

function bindingEditorSetSourceMetadata(session, candidate) {
    const { scheme, params } = session.simple;
    session.simple.candidate = candidate;
    if (candidate) session.sourceCandidates.set(scheme.name + ':' + params[0], candidate);
    const name = candidate?.displayName || params[0] || scheme.name;
    const providerName = padButtonBuilderProviderName(candidate?.providerId || scheme.name) || scheme.name;
    session.dialog.querySelector('[data-editor-source-name]').textContent = name;
    session.dialog.querySelector('[data-editor-source-id]').textContent =
        providerName + (name === params[0] ? '' : ' / ' + params[0]);
    session.simple.valueCandidate = candidate;
    if (candidate && scheme.name === 'ha') {
        try {
            session.simple.valueCandidate = padButtonBuilderProvider(candidate).selectField(candidate,
                session.dialog.querySelector('#binding-editor-path').value);
        } catch (error) {
            session.draftError = error.message;
            session.draftErrorField = 'path';
        }
    }
    bindingEditorRenderPaths(session);
}

function bindingEditorStopSourceLookup(session) {
    session.metadataController?.abort();
    session.metadataController = null;
}

async function bindingEditorRestoreSourceDetails(session) {
    const simple = session.simple;
    if (session.mode !== 'simple' || simple.scheme.name !== 'ha' || simple.candidate || session.metadataController) return;
    const provider = BUTTON_BUILDER_PROVIDERS.find(item => item.id === 'ha');
    if (!provider) return;
    const controller = new AbortController();
    session.metadataController = controller;
    const status = session.dialog.querySelector('[data-editor-source-status]');
    const retry = session.dialog.querySelector('[data-editor-source-retry]');
    status.textContent = 'Loading source details...';
    retry.hidden = true;
    let timedOut = false;
    const timeout = setTimeout(() => { timedOut = true; controller.abort(); }, 15000);
    const current = () => expressionBuilderSession === session && session.simple === simple &&
        session.mode === 'simple' && session.metadataController === controller &&
        session.target.isConnected && expressionBuilderContextMatches(session);
    try {
        const candidate = await provider.inspect({ entity_id: simple.params[0] }, controller.signal);
        if (!current() || controller.signal.aborted) return;
        for (const key of ['mode', 'decimals', 'unit', 'fallback']) {
            simple.selection[key] = session.dialog.querySelector('#binding-editor-format-' + key).value;
        }
        bindingEditorSetSourceMetadata(session, candidate);
        bindingEditorRenderFormat(session);
        status.textContent = '';
    } catch (error) {
        if (!current()) return;
        status.textContent = (timedOut ? 'Source details lookup timed out.' : error.message) +
            ' You can still edit the binding.';
        retry.hidden = false;
    } finally {
        clearTimeout(timeout);
        if (session.metadataController === controller) session.metadataController = null;
    }
}

function bindingEditorSelectSource(session, candidate) {
    const previous = session.simple;
    const token = padButtonBuilderProvider(candidate).buildBinding(candidate, { mode: 'raw', format: '', fallback: '',
        isWidgetBinding: bindingValidationOptions.get(session.target)?.isWidgetBinding === true });
    session.untouched = false;
    bindingEditorLoadDraft(session, token, candidate);
    if (!session.simple) {
        expressionBuilderRender(session);
        return;
    }
    if (previous) {
        session.simple.prefix = previous.prefix;
        session.simple.suffix = previous.suffix;
    }
    bindingEditorChooseValue(session, session.simple.valueCandidate, previous);
    bindingEditorSimpleUpdate(session);
}

function bindingEditorChooseValue(session, candidate, previous) {
    const simple = session.simple;
    const old = previous?.selection;
    const automatic = !previous || previous.automaticFormatting === true;
    const rawOnly = bindingValidationOptions.get(session.target)?.isWidgetBinding === true ||
        simple.scheme.format_param < 0;
    const sameSource = previous?.scheme.name === simple.scheme.name &&
        previous.params[0] === simple.params[0] && previous.valuePath === simple.valuePath;
    const sameUnit = typeof candidate.unit === 'string' &&
        ((previous?.valueCandidate?.unit === candidate.unit) || old?.unit.trim() === candidate.unit);
    const mode = rawOnly ? 'raw' : automatic ? bindingSourceSelection(candidate).mode :
        candidate.formatModes.includes(old.mode) ? old.mode : 'raw';
    const unit = mode === 'raw' ? '' : automatic ? candidate.unit || '' :
        sameSource || sameUnit ? old.unit : '';
    simple.selection = { mode, decimals: automatic ? 1 : old.decimals, unit, fallback: old?.fallback || '' };
    simple.automaticFormatting = automatic;
    simple.valueCandidate = candidate;
    bindingEditorRenderFormat(session);
    session.dialog.querySelector('[data-editor-source-status]').textContent = [
        old && mode !== old.mode && !automatic ? 'Display format reset: the new source does not support it.' : '',
        old?.unit && !unit && !automatic ? 'Unit cleared: the new source has a different or unknown unit.' : ''
    ].filter(Boolean).join(' ');
}

function bindingEditorSwitchMode(session) {
    bindingEditorCancelAutoTest(session);
    if (session.mode === 'syntax') {
        const parsed = bindingEditorParseDraft(session.input.value, bindingValidationOptions.get(session.target) || {});
        if (!parsed || (!session.result.valid && parsed.mode !== 'welcome')) return;
        const value = session.input.value;
        bindingEditorLoadDraft(session, value);
        session.untouched = true;
        expressionBuilderRender(session);
        if (session.mode === 'welcome') {
            expressionBuilderOpenBindingPicker(session);
            session.dialog.querySelector('[data-editor-picker-heading]').focus();
        } else {
            bindingEditorRestoreSourceDetails(session);
            session.dialog.querySelector(session.mode === 'simple' ? '[data-editor-change]' : '#expression-builder-input').focus();
        }
    } else {
        bindingEditorStopSourceLookup(session);
        if (session.pickerSession) bindingEditorClosePicker(session);
        session.input.value = session.result.fieldValue || '';
        session.mode = 'syntax';
        session.draftError = '';
        expressionBuilderRender(session);
        session.input.focus();
    }
}

function padButtonBuilderProviderName(id) {
    return BUTTON_BUILDER_PROVIDERS.find(provider => provider.id === id)?.name || '';
}

function bindingEditorSimpleUpdate(session) {
    session.untouched = false;
    session.draftError = '';
    session.draftErrorField = '';
    const root = session.dialog;
    const { scheme, params, pathIndex, prefix, suffix } = session.simple;
    let selection = session.simple.selection;
    for (const key of ['mode', 'decimals', 'unit', 'fallback']) {
        selection[key] = root.querySelector('#binding-editor-format-' + key).value;
    }
    root.querySelector('[data-editor-number]').hidden = selection.mode !== 'number';
    root.querySelectorAll('[data-editor-formatted]').forEach(node => {
        node.hidden = selection.mode === 'raw';
    });
    let errorField = 'path';
    try {
        const next = params.slice();
        const catalogFormat = pathIndex < 0 && !!session.simple.metadata;
        if (pathIndex >= 0) next[pathIndex] = root.querySelector('#binding-editor-path').value;
        if (pathIndex >= 0 && /[;[\]|]/.test(next[pathIndex])) throw new Error('The path cannot contain binding delimiters.');
        if (pathIndex >= 0 &&
            new TextEncoder().encode(next[pathIndex]).length > root.querySelector('#binding-editor-path').maxLength) {
            throw new Error('The path exceeds the supported UTF-8 byte limit.');
        }
        if (scheme.name === 'ha' && session.simple.candidate && next[pathIndex] !== session.simple.valuePath) {
            const previous = { ...session.simple, selection: { ...selection } };
            const candidate = padButtonBuilderProvider(session.simple.candidate)
                .selectField(session.simple.candidate, next[pathIndex]);
            session.simple.valuePath = next[pathIndex];
            bindingEditorChooseValue(session, candidate, previous);
            bindingEditorRenderPaths(session);
            selection = session.simple.selection;
        }
        if (pathIndex >= 0 && next[pathIndex] !== session.simple.valuePath) {
            session.simple.valuePath = next[pathIndex];
            bindingEditorRenderPaths(session);
        }
        errorField = selection.mode === 'number' && (!Number.isInteger(Number(selection.decimals)) ||
            Number(selection.decimals) < 0 || Number(selection.decimals) > 6) ? 'decimals' : 'unit';
        if (scheme.format_param >= 0) {
            while (next.length <= scheme.format_param) next.push('');
            next[scheme.format_param] = selection.mode === 'integer' ? session.simple.metadata.integer_format :
                bindingBuilderFormat(selection.mode, Number(selection.decimals),
                    selection.mode === 'raw' || catalogFormat ? '' : bindingBuilderUnitSuffix(selection.unit));
            if (['mqtt', 'ext'].includes(scheme.name) &&
                new TextEncoder().encode(next[scheme.format_param]).length >= 24) {
                throw new Error('The format must be shorter than 24 UTF-8 bytes.');
            }
        }
        if (selection.mode !== 'raw' && /[;[\]|]/.test(selection.unit))
            throw new Error('The unit cannot contain binding delimiters.');
        errorField = 'fallback';
        if (/[;[\]|]/.test(selection.fallback)) throw new Error('The fallback cannot contain binding delimiters.');
        while (next.length > scheme.min_params && next[next.length - 1] === '') next.pop();
        session.draft = prefix + '[' + scheme.name + ':' + next.join(';') +
            (selection.fallback ? '|' + selection.fallback : '') + ']' +
            (selection.mode === 'integer' || (catalogFormat && selection.mode !== 'raw')
                ? bindingBuilderUnitSuffix(selection.unit) : '') + suffix;
    } catch (error) {
        session.draftError = error.message;
        session.draftErrorField = errorField;
    }
    expressionBuilderRender(session);
}

function bindingEditorStartExpression(session, kind) {
    bindingEditorStopSourceLookup(session);
    if (session.pickerSession) bindingEditorClosePicker(session);
    session.dialog.querySelector('[data-editor-logic]').open = false;
    const current = session.mode === 'expression' ? session.input.value :
        session.simple ? bindingEditorRawSource(session) : '';
    session.untouched = false;
    session.mode = 'expression';
    session.prefix = session.suffix = '';
    session.draftError = '';
    const operand = current || 'value';
    session.input.value = kind === 'condition' ? operand + ' > 20\n  ? "Warm"\n  : "Cool"' :
        kind === 'threshold' ? 'threshold(' + operand + ', "Low", 20, "High")' :
        current ? current : 'value * 1.8 + 32';
    expressionBuilderRender(session);
    session.input.focus();
    const start = current ? session.input.value.length : session.input.value.indexOf('value');
    session.input.setSelectionRange(start, current ? start : start + 5);
    expressionBuilderCaptureSelection(session);
}

function bindingEditorRawSource(session) {
    const tokens = bindingTokenize(session.draft);
    const token = tokens[0];
    const outer = bindingSplitFallback(token.params);
    const params = bindingSplitParams(outer.params);
    const scheme = session.simple.scheme;
    if (scheme.format_param >= 0 && params.length > scheme.format_param) params[scheme.format_param] = '';
    while (params.length > scheme.min_params && params[params.length - 1] === '') params.pop();
    // Display formatting belongs on the expression result, not its numeric operand.
    const selection = session.simple.selection;
    session.dialog.querySelector('[data-expression-format]').checked = selection.mode === 'number';
    session.dialog.querySelector('[data-expression-decimals]').value = selection.decimals;
    session.dialog.querySelector('[data-expression-unit]').value = selection.unit;
    return '[' + scheme.name + ':' + params.join(';') +
        (outer.fallback ? '|' + outer.fallback : '') + ']';
}

function expressionBuilderOpenColorPicker(session) {
    if (!session.target.isConnected || !expressionBuilderContextMatches(session)) {
        expressionBuilderClose();
        return;
    }
    expressionBuilderCaptureSelection(session);
    const input = session.dialog.querySelector('[data-expression-color-staging]');
    input.value = '';
    padColorPopoverOpen(session.dialog.querySelector('[data-expression-color]'), input);
    if (typeof _cpPopover !== 'undefined' && _cpPopover) _cpPopover.returnFocus = session.input;
}

function expressionBuilderInsertText(session, text) {
    session.untouched = false;
    const range = session.selection || { start: session.input.selectionStart, end: session.input.selectionEnd };
    const value = session.input.value;
    session.input.value = value.slice(0, range.start) + text + value.slice(range.end);
    const caret = range.start + text.length;
    session.input.focus();
    session.input.setSelectionRange(caret, caret);
    expressionBuilderCaptureSelection(session);
    expressionBuilderRender(session);
}

function expressionBuilderApply(session) {
    const target = session.target;
    if (!target.isConnected || !expressionBuilderContextMatches(session)) {
        expressionBuilderClose();
        return;
    }
    if (target.value !== session.initialValue) {
        session.guardError = 'The field changed while this editor was open. Close and reopen before replacing it.';
        expressionBuilderRender(session);
        return;
    }
    expressionBuilderRender(session);
    if (!session.result.valid) return;
    target.value = session.result.fieldValue;
    target.dispatchEvent(new Event('input', { bubbles: true }));
    target.dispatchEvent(new Event('change', { bubbles: true }));
    expressionBuilderClose();
}

function expressionBuilderOpen(target, opener) {
    if (expressionBuilderSession || !expressionBuilderEligible(target) || !target.isConnected) return;
    const dialog = document.createElement('dialog');
    dialog.className = 'pad-button-builder portal-form expression-builder-dialog binding-editor-dialog binding-dialog';
    dialog.setAttribute('aria-labelledby', 'expression-builder-title');
    dialog.innerHTML = expressionBuilderDialogHTML();
    document.body.appendChild(dialog);
    const session = {
        dialog, target, opener: opener || document.activeElement,
        initialValue: target.value, untouched: true,
        input: dialog.querySelector('#expression-builder-input'),
        selection: { start: 0, end: 0 }, context: expressionBuilderCaptureContext(),
        colorInput: dialog.querySelector('[data-expression-color-staging]'), guardError: '',
        previewGeneration: 0, previewController: null, previewBinding: ''
    };
    expressionBuilderSession = session;
    const label = target.labels?.[0];
    dialog.querySelector('[data-editor-target]').textContent = label?.querySelector('.binding-field-title')?.textContent ||
        label?.childNodes[0]?.textContent?.trim() || 'Edit field';
    bindingEditorLoadDraft(session, target.value);
    expressionBuilderPreviewSet(session, 'empty');
    expressionBuilderRender(session);
    const close = () => expressionBuilderClose();
    dialog.querySelector('[data-expression-close]').addEventListener('click', close);
    dialog.querySelector('[data-expression-cancel]').addEventListener('click', close);
    dialog.querySelector('[data-expression-apply]').addEventListener('click', () => expressionBuilderApply(session));
    dialog.querySelector('[data-editor-test]').onclick = () => expressionBuilderTest(session);
    dialog.querySelector('[data-editor-reset]').onclick = () => bindingEditorReset(session);
    dialog.querySelector('[data-editor-change]').onclick = () => expressionBuilderOpenBindingPicker(session);
    dialog.querySelector('[data-editor-picker-back]').onclick = () => {
        bindingEditorClosePicker(session);
        bindingEditorRestoreSourceDetails(session);
        dialog.querySelector(session.mode === 'simple' ? '[data-editor-change]' : '#expression-builder-input').focus();
    };
    dialog.querySelectorAll('[data-editor-starter]').forEach(button => {
        button.onclick = () => bindingEditorStartExpression(session, button.dataset.editorStarter);
    });
    dialog.querySelector('[data-editor-syntax]').onclick = () => bindingEditorSwitchMode(session);
    dialog.querySelector('[data-editor-source-retry]').onclick = () => bindingEditorRestoreSourceDetails(session);
    const updateFormat = event => {
        if (event.target.matches('#binding-editor-format-mode, #binding-editor-format-decimals, #binding-editor-format-unit'))
            session.simple.automaticFormatting = false;
        bindingEditorSimpleUpdate(session);
    };
    dialog.querySelector('[data-editor-simple-format]').oninput = updateFormat;
    dialog.querySelector('[data-editor-simple-format]').onchange = event => {
        updateFormat(event);
        bindingEditorQueueTest(session);
    };
    dialog.querySelector('#binding-editor-paths').onclick = event => {
        const button = event.target.closest('[data-editor-value-path]');
        if (!button) return;
        dialog.querySelector('#binding-editor-path').value = button.dataset.editorValuePath;
        bindingEditorSimpleUpdate(session);
        dialog.querySelector('[data-editor-custom-path]').open = false;
        dialog.querySelectorAll('[data-editor-value-path]').forEach(value => {
            if (value.dataset.editorValuePath === session.simple.valuePath) value.focus();
        });
        bindingEditorQueueTest(session);
    };
    dialog.querySelector('#binding-editor-path').oninput = () => bindingEditorSimpleUpdate(session);
    dialog.querySelector('#binding-editor-path').onchange = event => {
        bindingEditorSimpleUpdate(session);
        const path = event.target.value;
        if (!path || session.simple.candidate?.fields?.some(field => field.path === path))
            bindingEditorQueueTest(session);
    };
    dialog.querySelector('[data-expression-binding]').addEventListener('click', () => expressionBuilderOpenBindingPicker(session));
    dialog.querySelector('[data-expression-color]').addEventListener('click', () => expressionBuilderOpenColorPicker(session));
    dialog.querySelector('[data-expression-reference]').addEventListener('click', () => {
        const resume = () => {
            if (expressionBuilderSession !== session || !session.dialog.isConnected) return;
            session.dialog.showModal();
            session.dialog.querySelector('[data-expression-reference]').focus();
        };
        bindingEditorCancelAutoTest(session);
        session.dialog.close();
        if (typeof showBindingHelp !== 'function' || !showBindingHelp(resume)) resume();
    });
    dialog.addEventListener('cancel', event => { event.preventDefault(); close(); });
    dialog.addEventListener('keydown', event => {
        if (event.key !== 'Escape') return;
        if (event.target.closest('.cdd-wrap.cdd-open')) return;
        event.preventDefault();
        event.stopPropagation();
        close();
    });
    session.input.addEventListener('select', () => expressionBuilderCaptureSelection(session));
    session.input.addEventListener('click', () => expressionBuilderCaptureSelection(session));
    session.input.addEventListener('keyup', () => expressionBuilderCaptureSelection(session));
    session.input.addEventListener('blur', () => expressionBuilderCaptureSelection(session));
    dialog.addEventListener('pointerdown', event => {
        if (event.target.closest('[data-expression-function], [data-expression-insert]')) expressionBuilderCaptureSelection(session);
    }, true);
    dialog.addEventListener('input', event => {
        if (event.target === session.colorInput) {
            const color = padColorNormalizeLiteral(session.colorInput.value);
            if (color) expressionBuilderInsertText(session, JSON.stringify(color));
            return;
        }
        if (event.target === session.input) expressionBuilderCaptureSelection(session);
        if (event.target.matches('[data-expression-format], [data-expression-decimals], [data-expression-unit], #expression-builder-input')) {
            session.untouched = false;
            expressionBuilderRender(session);
        }
    });
    dialog.addEventListener('change', event => {
        if (event.target.matches('[data-expression-function]')) {
            const snippet = expressionBuilderSnippet(event.target.value);
            event.target.value = '';
            if (snippet) expressionBuilderInsertSnippet(session, snippet);
        } else if (event.target.matches('[data-expression-format], [data-expression-decimals], [data-expression-unit]')) {
            session.untouched = false;
            expressionBuilderRender(session);
            if (session.mode === 'expression') bindingEditorQueueTest(session);
        }
    });
    dialog.showModal();
    if (session.mode === 'welcome') expressionBuilderOpenBindingPicker(session);
    else dialog.querySelector(session.mode === 'simple' ? '[data-editor-change]' : '#expression-builder-input').focus();
    bindingEditorRestoreSourceDetails(session);
    session.observer = new MutationObserver(() => {
        if (!session.target.isConnected || !expressionBuilderContextMatches(session)) expressionBuilderClose();
    });
    session.observer.observe(document.body, {
        childList: true, subtree: true, attributes: true, attributeFilter: ['class', 'hidden']
    });
}

function expressionBuilderClose() {
    const session = expressionBuilderSession;
    if (!session) return;
    expressionBuilderPreviewDispose(session);
    bindingEditorStopSourceLookup(session);
    session.pickerSession?.dispose();
    if (session.observer) session.observer.disconnect();
    if (typeof _cpPopover !== 'undefined' && _cpPopover && _cpPopover.target === session.colorInput) {
        padColorPopoverClose();
    }
    if (bindingValidationOptions.has(session.input)) bindingValidationOptions.delete(session.input);
    if (_bindingHelp.target === session.input) {
        _bindingHelp.target = null;
        _bindingHelp.targetFocused = false;
        _bindingHelp.opener = null;
    }
    session.dialog.close();
    session.dialog.remove();
    expressionBuilderSession = null;
    const restore = [session.opener, session.target].find(candidate =>
        candidate && candidate !== document.body && candidate.isConnected && typeof candidate.focus === 'function');
    if (restore) restore.focus();
}
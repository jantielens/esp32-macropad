const assert = require('assert');
const fs = require('fs');
const vm = require('vm');
const path = require('path');
const {execFileSync} = require('child_process');

const binary = process.env.ACTION_CATALOG_BINARY || path.resolve('build/host-tests/tests/test_action_parse');
const catalog = JSON.parse(execFileSync(binary, ['--catalog'], {encoding:'utf8'})).portal;
const elements = new Map();
const document = {
    getElementById(id) {
        if (!elements.has(id)) elements.set(id, {
            id, value:'', checked:false, style:{}, options:[], children:[], attributes:{},
            classList:{contains() { return false; }},
            getAttribute(name) { return this.attributes[name]; },
            setAttribute(name, value) { this.attributes[name] = value; },
            removeAttribute(name) { delete this.attributes[name]; },
            hasAttribute(name) { return Object.hasOwn(this.attributes, name); },
            replaceChildren() { this.children = []; },
            appendChild(child) { if (child.nodeType !== 3) this.children.push(child); },
            focus() {},
            setRangeText(text, start, end) {
                this.value = this.value.slice(0, start) + text + this.value.slice(end);
                this.selectionStart = this.selectionEnd = start + text.length;
            },
            dispatchEvent(event) { this.lastEvent = event; },
            setCustomValidity(message) { this.error = message; }
        });
        return elements.get(id);
    },
    createTextNode(text) { return {nodeType: 3, textContent: text}; },
    createElement(tag) {
        return {
            tagName: tag.toUpperCase(),
            setAttribute(name, value) { this[name] = value; },
            addEventListener(name, callback) { this[name] = callback; }
        };
    }
};
const context = {console, document, TextEncoder, Event, deviceInfoCache:{catalog, max_pads:6},
    escAttr(value) { return value || ''; },
    validateBinding() { return {valid:true, errors:[]}; }
};
vm.createContext(context);
vm.runInContext(fs.readFileSync('src/app/web/portal_action_editor.js', 'utf8'), context);

const prefix = 'cycle';
const action = {op:'pad.cycle', args:{direction:'previous', wrap:false, excluded_pads:'5, 1'}};
context.actionEditorLoad(prefix, action);
assert.deepStrictEqual(JSON.parse(JSON.stringify(context.actionEditorBuild(prefix))), action);
const exclusions = document.getElementById(prefix + '-op-pad.cycle-excluded_pads-fixed');
for (const value of ['0', '7', '1,bad', '1,']) {
    exclusions.value = value;
    assert.throws(() => context.actionEditorBuild(prefix), /comma-separated pad numbers/);
}
exclusions.value = '1, 6';
assert.strictEqual(context.actionEditorBuild(prefix).args.excluded_pads, '1, 6');
document.getElementById(prefix + '-op-pad.cycle-excluded_pads-dynamic').checked = true;
document.getElementById(prefix + '-op-pad.cycle-excluded_pads-template').value = '[var:excluded]';
assert.deepStrictEqual(JSON.parse(JSON.stringify(context.actionEditorBuild(prefix).args.excluded_pads)),
    {$template:'[var:excluded]'});

const option = {name:'type_after_transcription', label:'Type transcript automatically',
    type:'boolean', control:'checkbox', default:false, dynamic:false, optional:true};
const recording = {id:'voice_note.record.save', arguments:[option]};
catalog.push({type:'test_recording', operations:[recording]});
context.actionEditorLoad(prefix, {op:recording.id, args:{type_after_transcription:true}});
assert.strictEqual(context.actionEditorBuild(prefix).args.type_after_transcription, true);
document.getElementById(prefix + '-op-' + recording.id + '-type_after_transcription-fixed').checked = false;
assert.strictEqual(context.actionEditorBuild(prefix).args.type_after_transcription, false);
option.control = 'hidden';
context.actionEditorLoad(prefix, {op:recording.id, args:{type_after_transcription:true}});
assert.strictEqual(context.actionEditorBuild(prefix).args.type_after_transcription, true);

for (const file of ['portal_widget_editor.js', 'portal_widget_slider.js', 'portal_widget_numericrocker.js',
    'portal_widget_toggle.js', 'portal_widget_list.js', 'portal_widget_option_selector.js']) {
    vm.runInContext(fs.readFileSync('src/app/web/' + file, 'utf8'), context);
}
const widget = document.getElementById('pad-edit-widget-type');
const seconds = prefix + '-op-timer.start_down-seconds';
const bindingInput = document.getElementById(seconds + '-template');
const hints = document.getElementById(seconds + '-binding-suggestions');
context.actionEditorHTML(prefix, '', {bindingSuggestions: () => context.padWidgetActionBindings('tap')});
widget.value = 'slider';
bindingInput.value = 'custom';
context.actionEditorOperationRefresh(prefix, 'timer.start_down');
assert.strictEqual(bindingInput.value, 'custom', 'Suggestions never automatically replace custom input');
assert.strictEqual(bindingInput.placeholder, '[event:value]');
assert.strictEqual(document.getElementById(seconds + '-example').hidden, true);
assert.strictEqual(hints.children[0].textContent, '[event:value]');
assert.strictEqual(hints.children[0].tagName, 'A');
bindingInput.selectionStart = bindingInput.selectionEnd = 3;
bindingInput.setAttribute('data-dynamic-waiting', '1');
let preventedNavigation = false;
hints.children[0].click({preventDefault() { preventedNavigation = true; }});
assert.strictEqual(preventedNavigation, true, 'Insertion links do not navigate away from the editor');
assert.strictEqual(bindingInput.value, 'cus[event:value]tom');
assert.strictEqual(bindingInput.lastEvent.type, 'input');
assert.strictEqual(bindingInput.lastEvent.bubbles, true);
assert.strictEqual(bindingInput.hasAttribute('data-dynamic-waiting'), false);
bindingInput.selectionStart = 0;
bindingInput.selectionEnd = bindingInput.value.length;
hints.children[0].click({preventDefault() {}});
assert.strictEqual(bindingInput.value, '[event:value]', 'Explicit selection can replace text');

widget.value = 'numericrocker';
assert.strictEqual(context.padWidgetActionBindings('tap').length, 0, 'Center tap has no adjustment event');
assert.strictEqual(context.padWidgetActionBindings('adjust')[0].token, '[event:step]');
widget.value = 'slider';
assert.strictEqual(context.padWidgetActionBindings('lp').length, 0);
widget.value = 'toggle';
assert.strictEqual(context.padWidgetActionBindings('lp')[0].token, '[event:value]');

context.deviceInfoCache.list_sources = [
    {token: '[pad:pads]', fields: [{name: 'id', description: 'Screen ID'}, {name: 'title'}]},
    {token: '[health:metrics]', fields: [{name: 'value', description: 'Metric value'}]}
];
widget.value = 'list';
const source = document.getElementById('pad-edit-list-source');
source.value = '[pad:pads]';
context.actionEditorOperationRefresh(prefix, 'timer.start_down');
assert.deepStrictEqual(hints.children.map(link => link.textContent), ['[item:id]', '[item:title]']);
source.value = '[health:metrics]';
context.actionEditorOperationRefresh(prefix, 'timer.start_down');
assert.deepStrictEqual(hints.children.map(link => link.textContent), ['[item:value]']);
assert.strictEqual(bindingInput.value, '[event:value]', 'Source changes preserve the entered binding');
source.value = '[missing:source]';
assert.strictEqual(context.padWidgetActionBindings('tap').length, 0);
widget.value = 'option_selector';
document.getElementById('pad-edit-option-source').value = '[pad:pads]';
assert.deepStrictEqual(Array.from(context.padWidgetActionBindings('tap'), binding => binding.token),
    ['[event:value]', '[item:id]', '[item:title]']);
document.getElementById('pad-edit-option-source').value = '';
assert.strictEqual(context.padWidgetActionBindings('tap').length, 1);

widget.value = '';
context.actionEditorOperationRefresh(prefix, 'timer.start_down');
assert.strictEqual(hints.children.length, 0);
assert.strictEqual(document.getElementById(seconds + '-example').hidden, false);
assert.strictEqual(bindingInput.placeholder,
    context.actionEditorOperation('timer.start_down').arguments.find(argument => argument.name === 'seconds').example);
widget.value = 'slider';
context.actionEditorHTML('boot', '', {});
context.actionEditorOperationRefresh('boot', 'timer.start_down');
assert.strictEqual(document.getElementById('boot-op-timer.start_down-seconds-binding-suggestions').children.length, 0,
    'Non-widget action hosts do not inherit widget suggestions');
console.log('portal_action_editor_cycle: PASS');

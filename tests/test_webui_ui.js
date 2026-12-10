#!/usr/bin/env node
'use strict';
// Browser-level smoke test for template/magisk_module/webroot/webui.js
// using a fake DOM and both bridge shapes (APatch sync string, KernelSU callback).
// Run: node tests/test_webui_ui.js

const fs = require('fs');
const path = require('path');
const vm = require('vm');

const ROOT = path.resolve(__dirname, '..');
const BRIDGE_JS = fs.readFileSync(path.join(ROOT, 'template/magisk_module/webroot/bridge.js'), 'utf8');
const WEBUI_JS = fs.readFileSync(path.join(ROOT, 'template/magisk_module/webroot/webui.js'), 'utf8');

const IDS = [
    'banner', 'currentPackage', 'currentSource', 'dumpPath', 'updatedAt', 'pkgInput',
    'dumpPathInput', 'packageList', 'includeSystem', 'appCount', 'saveTarget',
    'refreshList', 'disableTarget', 'forceStop', 'message', 'activeConfig',
    'backupConfig', 'modulePath', 'noBridge', 'manualCommands',
];

function makeElement(id) {
    const listeners = {};
    return {
        id,
        textContent: '',
        className: '',
        value: '',
        checked: false,
        disabled: false,
        children: [],
        classList: {
            add() {},
            remove() {},
            contains() { return false; },
        },
        addEventListener(name, fn) { (listeners[name] = listeners[name] || []).push(fn); },
        replaceChildren(...nodes) { this.children = nodes; },
        appendChild(node) { this.children.push(node); },
        focus() {},
        click(name) {
            for (const fn of listeners[name] || []) fn();
        },
    };
}

function makeDocument(elements) {
    return {
        readyState: 'complete',
        activeElement: null,
        getElementById: id => elements.get(id) || null,
        createElement: tag => ({
            tagName: tag,
            value: '',
            text: '',
            children: [],
            appendChild(child) { this.children.push(child); },
        }),
        addEventListener() {},
    };
}

function argsOf(command) {
    return command.split('webui.sh').pop().trim().split(/\s+/)
        .map(part => part.replace(/^'|'$/g, ''))
        .filter(Boolean);
}

function stdoutFor(config, packages, command) {
    const args = argsOf(command);
    const cmd = args[0];
    if (cmd === 'get') return JSON.stringify(config);
    if (cmd === 'set') {
        config.enabled = true;
        config.package = args[1] || '';
        config.dumpPath = args[2] || '';
        return JSON.stringify(config);
    }
    if (cmd === 'clear') {
        config.enabled = false;
        config.package = '';
        return JSON.stringify(config);
    }
    if (cmd === 'list-json') return JSON.stringify(packages);
    return 'ok';
}

function setup({ config, packages, style, withPm }) {
    const elements = new Map(IDS.map(id => [id, makeElement(id)]));
    const sandbox = {
        console,
        setTimeout,
        clearTimeout,
        Promise,
        document: makeDocument(elements),
    };
    vm.createContext(sandbox);
    vm.runInContext('this.window = this;', sandbox);

    const commands = [];
    let exec;
    if (style === 'callback') {
        // Three parameters => bridge.js uses exec(cmd, options, callback).
        // The callback argument is a global function name, like the real bridge.
        exec = function (cmd, options, callback) {
            commands.push(cmd);
            const cb = typeof callback === 'function' ? callback : sandbox[callback];
            cb(0, stdoutFor(config, packages, cmd), '');
        };
    } else {
        // One parameter => APatch-style sync string return.
        exec = cmd => {
            commands.push(cmd);
            return stdoutFor(config, packages, cmd);
        };
    }

    const bridge = {
        exec,
        moduleInfo: () => JSON.stringify({ modDir: '/data/adb/modules/zygisk_il2cppdumper' }),
    };
    if (withPm) {
        bridge.pm = {
            listPackages: () => packages,
            getPackagesInfo: list => list.map(p => ({ packageName: p, appLabel: p })),
        };
    }
    sandbox.ksu = bridge;

    vm.runInContext(BRIDGE_JS, sandbox);
    vm.runInContext(WEBUI_JS, sandbox);
    return { elements, commands };
}

async function waitFor(predicate, label, timeoutMs = 2000) {
    const start = Date.now();
    while (Date.now() - start < timeoutMs) {
        if (predicate()) return;
        await new Promise(resolve => setTimeout(resolve, 10));
    }
    throw new Error(`Timed out waiting for ${label}`);
}

async function scenario(name, { config, packages, style, withPm, expectListJson,
                             newDumpPath, expectDumpPath }) {
    const { elements, commands } = setup({ config, packages, style, withPm });

    await waitFor(
        () => elements.get('currentPackage').textContent !== '' ||
            elements.get('banner').className.includes('error'),
        'initial target'
    );
    if (elements.get('banner').className.includes('error')) {
        throw new Error(`initial load failed: ${elements.get('banner').textContent}`);
    }

    const initial = {
        current: elements.get('currentPackage').textContent,
        source: elements.get('currentSource').textContent,
        count: elements.get('appCount').textContent,
        options: elements.get('packageList').children.length,
        usedListJson: commands.some(cmd => argsOf(cmd)[0] === 'list-json'),
        bannerOk: !elements.get('banner').className.includes('error'),
    };

    if (initial.current !== config.package) throw new Error(`initial target ${initial.current}`);
    const expectedInitialDump = config.dumpPath ||
        (config.package ? `/data/data/${config.package}/files/dump.cs` : '');
    if (elements.get('dumpPath').textContent !== expectedInitialDump) {
        throw new Error(`initial dump path ${elements.get('dumpPath').textContent}, expected ${expectedInitialDump}`);
    }
    if (initial.options !== packages.length) throw new Error(`expected ${packages.length} options, got ${initial.options}`);
    if (initial.usedListJson !== expectListJson) {
        throw new Error(`list-json used=${initial.usedListJson}, expected ${expectListJson}`);
    }
    if (!initial.bannerOk) throw new Error('error banner on initial load');

    // Save a new target through the UI button.
    elements.get('pkgInput').value = 'com.example.other';
    if (newDumpPath !== undefined) elements.get('dumpPathInput').value = newDumpPath;
    elements.get('saveTarget').click('click');
    await waitFor(() => elements.get('currentPackage').textContent === 'com.example.other', 'saved target');

    const savedCommand = commands.some(cmd => {
        const args = argsOf(cmd);
        return args[0] === 'set' && args[1] === 'com.example.other';
    });
    if (elements.get('currentPackage').textContent !== 'com.example.other') {
        throw new Error('save through UI did not update the target');
    }
    if (!savedCommand) throw new Error('save did not invoke webui.sh set <package>');

    if (expectDumpPath !== undefined) {
        const saveCmd = commands.find(cmd => {
            const args = argsOf(cmd);
            return args[0] === 'set' && args[1] === 'com.example.other';
        });
        if (!saveCmd) throw new Error('save command not found');
        const saveArgs = argsOf(saveCmd);
        if (saveArgs[2] !== expectDumpPath) {
            throw new Error(`expected dump path ${expectDumpPath}, got ${saveArgs[2]}`);
        }
        if (elements.get('dumpPath').textContent !== expectDumpPath) {
            throw new Error(`displayed dump path ${elements.get('dumpPath').textContent}`);
        }
    }

    console.log(`ok - ${name}: target=${initial.current} packages=${initial.options} ` +
        `listJson=${initial.usedListJson} saved=${elements.get('currentPackage').textContent} ` +
        `savedCmd=${savedCommand}`);
}

(async () => {
    let failures = 0;
    const run = async (name, opts) => {
        try {
            await scenario(name, opts);
        } catch (error) {
            failures++;
            console.log(`not ok - ${name}: ${error.message}`);
        }
    };

    await run('APatch sync bridge + pm.listPackages', {
        config: { enabled: true, package: 'com.example.game', updatedAt: 1700000000, source: 'config' },
        packages: ['com.foo', 'com.bar'],
        style: 'sync',
        withPm: true,
        expectListJson: false,
    });

    await run('KernelSU callback bridge + list-json fallback', {
        config: { enabled: true, package: 'com.example.game', updatedAt: 1700000000, source: 'config' },
        packages: ['com.foo', 'com.bar'],
        style: 'callback',
        withPm: false,
        expectListJson: true,
    });

    await run('APatch sync bridge + custom dump path', {
        config: { enabled: true, package: 'com.example.game', dumpPath: '',
                  updatedAt: 1700000000, source: 'config' },
        packages: ['com.foo', 'com.bar'],
        style: 'sync',
        withPm: true,
        expectListJson: false,
        newDumpPath: '/sdcard/Download/dump.cs',
        expectDumpPath: '/sdcard/Download/dump.cs',
    });

    console.log(failures === 0 ? '\nAll UI scenarios passed.' : `\n${failures} UI scenario(s) failed.`);
    process.exit(failures === 0 ? 0 : 1);
})();
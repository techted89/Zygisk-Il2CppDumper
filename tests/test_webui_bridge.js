#!/usr/bin/env node
'use strict';
// Host tests for template/magisk_module/webroot/bridge.js
// Run: node tests/test_webui_bridge.js

const assert = require('assert');
const BR = require('../template/magisk_module/webroot/bridge.js');

const tests = [];
const pending = [];
let passes = 0;
let failures = 0;
let total = 0;

function test(name, fn) {
    pending.push({ name, fn });
}

function finishCheck(name, error) {
    total++;
    if (error) {
        failures++;
        console.log(`not ok ${total} - ${name}: ${error.message}`);
    } else {
        passes++;
        console.log(`ok ${total} - ${name}`);
    }
}

function check(name, fn) {
    try {
        fn();
        finishCheck(name, null);
    } catch (error) {
        finishCheck(name, error);
    }
}

async function checkAsync(name, fn) {
    try {
        await fn();
        finishCheck(name, null);
    } catch (error) {
        finishCheck(name, error);
    }
}

// --- bridge selection ------------------------------------------------------
test('pickBridge prefers ksu', () => {
    const ksu = { exec() {} };
    const apatch = { exec() {} };
    assert.strictEqual(BR.pickBridge({ ksu, apatch }), ksu);
});

test('pickBridge falls back to apatch', () => {
    const apatch = { exec() {} };
    assert.strictEqual(BR.pickBridge({ apatch }), apatch);
});

test('pickBridge handles APatch casing', () => {
    const upper = { exec() {} };
    assert.strictEqual(BR.pickBridge({ APatch: upper }), upper);
});

test('pickBridge returns null without exec', () => {
    assert.strictEqual(BR.pickBridge({}), null);
    assert.strictEqual(BR.pickBridge(null), null);
});

// --- execBridge: APatch sync string -----------------------------------------
checkAsync('execBridge arity 1 sync string', async () => {
    const root = {};
    const bridge = { exec(cmd) { return cmd + '!'; } };
    const result = await BR.execBridge(root, bridge, 'hi');
    assert.strictEqual(result.errno, 0);
    assert.strictEqual(result.stdout, 'hi!');
    assert.strictEqual(result.stderr, '');
});

checkAsync('execBridge arity 1 Promise object', async () => {
    const root = {};
    const bridge = { exec: async () => ({ errno: 0, stdout: 'p', stderr: 'e' }) };
    const result = await BR.execBridge(root, bridge, 'x');
    assert.strictEqual(result.stdout, 'p');
    assert.strictEqual(result.stderr, 'e');
});

checkAsync('execBridge arity 1 Promise string', async () => {
    const root = {};
    const bridge = { exec: async () => 'async-out' };
    const result = await BR.execBridge(root, bridge, 'x');
    assert.strictEqual(result.stdout, 'async-out');
});

checkAsync('execBridge arity 1 sync throw', async () => {
    const root = {};
    const bridge = { exec() { throw new Error('boom'); } };
    const result = await BR.execBridge(root, bridge, 'x');
    assert.strictEqual(result.errno, -1);
    assert.ok(result.stderr.includes('boom'));
});

// --- execBridge: callback bridges --------------------------------------------
checkAsync('execBridge arity 2 callback name', async () => {
    const root = {};
    let seenCallback = null;
    const bridge = {
        exec(cmd, callback) {
            seenCallback = callback;
            root[callback](0, 'cb-out', 'cb-err');
        },
    };
    const result = await BR.execBridge(root, bridge, 'cmd');
    assert.strictEqual(result.stdout, 'cb-out');
    assert.strictEqual(result.stderr, 'cb-err');
    assert.strictEqual(typeof seenCallback, 'string');
    assert.strictEqual(root[seenCallback], undefined, 'callback global cleaned up');
});

checkAsync('execBridge arity 3 options and callback', async () => {
    const root = {};
    let seenOptions = null;
    let seenCallback = null;
    const bridge = {
        exec(cmd, options, callback) {
            seenOptions = options;
            seenCallback = callback;
            root[callback](3, 'three-out', '');
        },
    };
    const result = await BR.execBridge(root, bridge, 'cmd');
    assert.strictEqual(seenOptions, '{}');
    assert.strictEqual(typeof seenCallback, 'string');
    assert.strictEqual(result.stdout, 'three-out');
    assert.strictEqual(result.errno, 3);
});

checkAsync('execBridge arity 2 timeout', async () => {
    const root = {};
    const bridge = { exec(cmd, callback) { /* never calls back */ } };
    const result = await BR.execBridge(root, bridge, 'cmd', 20);
    assert.strictEqual(result.errno, -1);
    assert.ok(result.stderr.includes('Timed out'));
    assert.strictEqual(Object.keys(root).filter(key => key.startsWith('il2cppExecCallback')).length, 0);
});

// --- package normalization ----------------------------------------------------
check('normalizePackages array', () => {
    assert.deepStrictEqual(BR.normalizePackages(['b', 'a', 'b']), ['b', 'a']);
});

check('normalizePackages JSON string', () => {
    assert.deepStrictEqual(BR.normalizePackages('["x.y", "a.b"]'), ['x.y', 'a.b']);
});

check('normalizePackages newline string', () => {
    assert.deepStrictEqual(BR.normalizePackages('x.pkg\na.b\n'), ['x.pkg', 'a.b']);
});

check('normalizePackages object packages', () => {
    assert.deepStrictEqual(BR.normalizePackages({ packages: ['one.two'] }), ['one.two']);
});

check('normalizePackages empty and garbage', () => {
    assert.deepStrictEqual(BR.normalizePackages(''), []);
    assert.deepStrictEqual(BR.normalizePackages(null), []);
    assert.deepStrictEqual(BR.normalizePackages({}), []);
});

// --- moduleInfo directory extraction ------------------------------------------
check('moduleDirFromInfo JSON string', () => {
    assert.strictEqual(
        BR.moduleDirFromInfo('{"modDir":"/data/adb/modules/zygisk_il2cppdumper"}'),
        '/data/adb/modules/zygisk_il2cppdumper'
    );
});

check('moduleDirFromInfo object fields', () => {
    assert.strictEqual(BR.moduleDirFromInfo({ dir: '/data/adb/modules/x' }), '/data/adb/modules/x');
    assert.strictEqual(BR.moduleDirFromInfo({ moduleDir: '/m' }), '/m');
});

check('moduleDirFromInfo rejects junk', () => {
    assert.strictEqual(BR.moduleDirFromInfo('not json'), null);
    assert.strictEqual(BR.moduleDirFromInfo({ modDir: 'relative/path' }), null);
    assert.strictEqual(BR.moduleDirFromInfo(null), null);
});

// --- callBridgeMethod ---------------------------------------------------------
checkAsync('callBridgeMethod missing returns undefined', async () => {
    assert.strictEqual(await BR.callBridgeMethod({}, 'pm.listPackages', ['user']), undefined);
});

checkAsync('callBridgeMethod nested and rejection', async () => {
    const bridge = { pm: { listPackages: async () => ['a.b'] } };
    assert.deepStrictEqual(await BR.callBridgeMethod(bridge, 'pm.listPackages', ['user']), ['a.b']);

    const failing = { pm: { listPackages: () => Promise.reject(new Error('nope')) } };
    assert.strictEqual(await BR.callBridgeMethod(failing, 'pm.listPackages', ['user']), undefined);
});

(async () => {
    for (const item of pending) {
        await checkAsync(item.name, item.fn);
    }
    console.log(`\n${passes} checks, ${failures} failures`);
    process.exit(failures === 0 ? 0 : 1);
})();
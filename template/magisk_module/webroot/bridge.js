// Bridge compatibility helpers for module WebUIs.
//
// KernelSU, APatch and FolkPatch expose slightly different WebView bridges:
//   - APatch/FolkPatch: exec(cmd) returns stdout as a string (sync)
//   - KernelSU:        exec(cmd, options, callback) or exec(cmd, callback)
//   - npm-style bridges: exec(cmd) returns a Promise resolving to
//     { errno, stdout, stderr }
//
// This file keeps those differences in one place so the page never builds an
// arbitrary shell command and never assumes a single manager API.
//
// Browser: attaches window.Il2CppBridge. Node/CJS: exports the same object.

(function (root) {
    'use strict';

    function pickBridge(root) {
        const candidates = [root && root.ksu, root && root.apatch, root && root.APatch];
        for (const candidate of candidates) {
            if (candidate && typeof candidate.exec === 'function') return candidate;
        }
        return null;
    }

    // Call a (possibly nested) bridge method and normalize its return value to
    // a Promise. Returns undefined when the method is missing/threw so callers
    // can fall back to another bridge or to the webui.sh CLI.
    function callBridgeMethod(bridge, path, args) {
        let target = bridge;
        for (const key of String(path).split('.')) {
            if (target == null) return Promise.resolve(undefined);
            target = target[key];
        }
        if (typeof target !== 'function') return Promise.resolve(undefined);

        let result;
        try {
            result = target.apply(bridge, args || []);
        } catch (error) {
            return Promise.resolve(undefined);
        }
        if (result && typeof result.then === 'function') {
            return result.then(value => value, () => undefined);
        }
        return Promise.resolve(result);
    }

    // Accept arrays, JSON strings, newline lists, or {packages:[...]}.
    function normalizePackages(value) {
        if (value === undefined || value === null) return [];
        if (Array.isArray(value)) return [...new Set(value.map(String))];
        if (typeof value === 'string') {
            const text = value.trim();
            if (!text) return [];
            if (text.charAt(0) === '[') {
                try {
                    const parsed = JSON.parse(text);
                    if (Array.isArray(parsed)) return [...new Set(parsed.map(String))];
                } catch (error) {
                    // Fall through to newline handling.
                }
            }
            return text.split(/\r?\n/).map(item => item.trim()).filter(Boolean);
        }
        if (typeof value === 'object') {
            if (Array.isArray(value.packages)) return [...new Set(value.packages.map(String))];
            if (Array.isArray(value.data)) return [...new Set(value.data.map(String))];
        }
        return [];
    }

    // moduleInfo() returns a JSON string on KernelSU/KsuWebUI and may return an
    // object on other bridges. Accept the common directory field names.
    function moduleDirFromInfo(value) {
        if (!value) return null;
        let info = value;
        if (typeof info === 'string') {
            try {
                info = JSON.parse(info);
            } catch (error) {
                return null;
            }
        }
        if (!info || typeof info !== 'object') return null;
        const dir = info.modDir || info.moduleDir || info.dir || info.path || info.modulePath;
        return typeof dir === 'string' && dir.charAt(0) === '/' ? dir : null;
    }

    // Execute a shell command through the bridge and resolve to
    // { errno, stdout, stderr }. Supports sync-string, callback-name, and
    // Promise bridges without changing call sites.
    function execBridge(root, bridge, command, timeoutMs) {
        return new Promise((resolve, reject) => {
            const fn = bridge && bridge.exec;
            if (typeof fn !== 'function') {
                reject(new Error('exec bridge unavailable'));
                return;
            }

            const timeout = timeoutMs || 15000;
            execBridge.counter = (execBridge.counter || 0) + 1;
            const callbackName = 'il2cppExecCallback' + execBridge.counter;
            let settled = false;
            let timer = null;

            const finish = (errno, stdout, stderr) => {
                if (settled) return;
                settled = true;
                if (timer !== null) clearTimeout(timer);
                try { delete root[callbackName]; } catch (error) { /* ignore */ }
                resolve({
                    errno: Number(errno),
                    stdout: stdout == null ? '' : String(stdout),
                    stderr: stderr == null ? '' : String(stderr),
                });
            };

            root[callbackName] = (errno, stdout, stderr) => finish(errno, stdout, stderr);
            timer = setTimeout(() => finish(-1, '', 'Timed out waiting for the root bridge'), timeout);

            // Arity is the reliable signal for the raw Java bridges:
            //   1 -> exec(cmd) returns stdout (APatch) or a Promise (npm-style)
            //   2 -> exec(cmd, callbackFunc)
            //   3 -> exec(cmd, options, callbackFunc)
            const args = fn.length >= 3
                ? [command, '{}', callbackName]
                : fn.length === 2
                    ? [command, callbackName]
                    : [command];

            let result;
            try {
                result = fn.apply(bridge, args);
            } catch (error) {
                finish(-1, '', error && error.message ? error.message : String(error));
                return;
            }

            if (typeof result === 'string') {
                finish(0, result, '');
            } else if (result && typeof result.then === 'function') {
                result.then(value => {
                    if (value && typeof value === 'object') {
                        finish(value.errno ?? 0, value.stdout ?? '', value.stderr ?? '');
                    } else {
                        finish(0, value == null ? '' : String(value), '');
                    }
                }, error => {
                    finish(-1, '', error && error.message ? error.message : String(error));
                });
            } else if (fn.length <= 1) {
                // Sync bridge that produced no usable output.
                finish(-1, '', 'exec returned no output');
            }
            // Arity 2/3 with an undefined result: the bridge invokes the
            // callback; the timeout guards against a silent failure.
        });
    }

    const api = {
        pickBridge,
        callBridgeMethod,
        normalizePackages,
        moduleDirFromInfo,
        execBridge,
    };

    if (typeof module !== 'undefined' && module.exports) module.exports = api;
    root.Il2CppBridge = api;
})(typeof globalThis !== 'undefined' ? globalThis : this);
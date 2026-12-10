'use strict';

// Il2CppDumper WebUI frontend.
//
// The page is served by KernelSU/APatch/FolkPatch from the module's webroot. All writes
// go through the small webui.sh allow-list (get/set/clear/reset/sync/list/list-json/
// force-stop/path); this page never builds an arbitrary shell command.

const MODULE_ID = 'zygisk_il2cppdumper';
const FALLBACK_MODULE_DIR = '/data/adb/modules/' + MODULE_ID;
const FALLBACK_BACKUP_CONFIG = '/data/adb/zygisk_il2cppdumper/config.json';

const BRIDGE = (typeof window !== 'undefined' && window.Il2CppBridge) || null;

let bridge = null;
let moduleDir = FALLBACK_MODULE_DIR;
let backupConfig = FALLBACK_BACKUP_CONFIG;

const PACKAGE_RE = /^[A-Za-z0-9_]+(\.[A-Za-z0-9_]+)+$/;
const MAX_PACKAGE_LENGTH = 255;

const SOURCE_LABELS = {
    config: 'Saved config',
    file: 'Saved config',
    legacy: 'Legacy target_package',
    default: 'Compiled default (no override)',
    reset: 'Reset (compiled default)',
    'config-invalid': 'Invalid config',
    'legacy-invalid': 'Invalid legacy target',
    'config-error': 'Config read error',
    none: 'No target',
};

const els = {
    banner: document.getElementById('banner'),
    currentPackage: document.getElementById('currentPackage'),
    currentSource: document.getElementById('currentSource'),
    dumpPath: document.getElementById('dumpPath'),
    updatedAt: document.getElementById('updatedAt'),
    pkgInput: document.getElementById('pkgInput'),
    dumpPathInput: document.getElementById('dumpPathInput'),
    packageList: document.getElementById('packageList'),
    includeSystem: document.getElementById('includeSystem'),
    appCount: document.getElementById('appCount'),
    saveTarget: document.getElementById('saveTarget'),
    refreshList: document.getElementById('refreshList'),
    disableTarget: document.getElementById('disableTarget'),
    forceStop: document.getElementById('forceStop'),
    message: document.getElementById('message'),
    activeConfig: document.getElementById('activeConfig'),
    backupConfig: document.getElementById('backupConfig'),
    modulePath: document.getElementById('modulePath'),
    noBridge: document.getElementById('noBridge'),
    manualCommands: document.getElementById('manualCommands'),
};

let busy = false;
let currentConfig = { enabled: false, package: '', dumpPath: '', source: 'default' };

function setBanner(kind, text) {
    els.banner.className = 'banner ' + kind;
    els.banner.textContent = text;
}

function setMessage(text, kind) {
    els.message.className = 'message' + (kind ? ' ' + kind : '');
    els.message.textContent = text;
}

function shellQuote(value) {
    return "'" + String(value).replace(/'/g, "'\\''") + "'";
}

function validatePackage(value) {
    const pkg = String(value || '').trim();
    if (!pkg || pkg.length > MAX_PACKAGE_LENGTH) return null;
    if (!PACKAGE_RE.test(pkg)) return null;
    return pkg;
}

function validateDumpPath(value) {
    const path = String(value || '');
    if (path.length > 1024) return null;
    if (path && path[0] !== '/') return null;
    if (path.includes('"') || path.includes('\\')) return null;
    for (const ch of path) {
        const code = ch.charCodeAt(0);
        if (code < 0x20 || code === 0x7f) return null;
    }
    if (path.includes('/../') || path.startsWith('/../') || path.endsWith('/..')) {
        return null;
    }
    return path;
}

function execWith(activeBridge, command) {
    if (!BRIDGE) return Promise.reject(new Error('WebUI bridge helpers not loaded'));
    return BRIDGE.execBridge(window, activeBridge, command);
}

// Resolve the real module directory through moduleInfo() when available and
// probe candidates with `webui.sh get` (APatch/FolkPatch module dirs can
// differ from the Magisk path, and moduleInfo may be absent).
async function resolveEnvironment(activeBridge) {
    let info = null;
    try {
        info = await BRIDGE.callBridgeMethod(activeBridge, 'moduleInfo', []);
    } catch (error) {
        info = null;
    }

    const candidates = [];
    const fromInfo = BRIDGE.moduleDirFromInfo(info);
    if (fromInfo) candidates.push(fromInfo);
    candidates.push(FALLBACK_MODULE_DIR);

    let chosen = FALLBACK_MODULE_DIR;
    for (const dir of candidates) {
        const probe = await execWith(activeBridge,
            '/system/bin/sh ' + shellQuote(dir + '/webui.sh') + ' get');
        if (probe.errno === 0) {
            chosen = dir;
            break;
        }
    }

    // Backup convention: /data/adb/<module-id>/config.json next to modules/.
    const modulesMatch = chosen.match(/^(.*\/modules)\/[^/]+$/);
    return {
        moduleDir: chosen,
        backupConfig: modulesMatch
            ? modulesMatch[1] + '/' + MODULE_ID + '/config.json'
            : FALLBACK_BACKUP_CONFIG,
    };
}

async function runScript(args) {
    if (!bridge) return Promise.reject(new Error('No root WebUI bridge'));
    const command = '/system/bin/sh ' +
        [moduleDir + '/webui.sh', ...args].map(shellQuote).join(' ');
    return execWith(bridge, command);
}

function renderConfig(cfg) {
    const pkg = cfg.package || '';
    const updated = Number(cfg.updatedAt);

    const custom = cfg.dumpPath || '';
    const effective = custom || (pkg ? `/data/data/${pkg}/files/dump.cs` : '');
    els.currentPackage.textContent = pkg || '—';
    els.currentSource.textContent = SOURCE_LABELS[cfg.source] || cfg.source || 'unknown';
    els.dumpPath.textContent = effective || '—';
    els.updatedAt.textContent = Number.isFinite(updated) && updated > 0
        ? new Date(updated * 1000).toLocaleString()
        : '—';
    if (document.activeElement !== els.dumpPathInput) {
        els.dumpPathInput.value = custom;
    }

    if (cfg.error) {
        setBanner('error', `Config error: ${cfg.error}`);
    } else if (cfg.enabled && pkg) {
        setBanner('ok', `Target set: ${pkg}`);
    } else if (cfg.source === 'default') {
        setBanner('warn', 'No saved target. This build will use its compiled default until you save a package.');
    } else if (cfg.enabled === false) {
        setBanner('warn', 'Target disabled. The module will not inject on next app start until you save a target or reset to the compiled default.');
    } else {
        setBanner('warn', 'No target saved.');
    }

    els.activeConfig.textContent = moduleDir + '/config.json';
    els.backupConfig.textContent = backupConfig;
    els.modulePath.textContent = moduleDir;

    if (document.activeElement !== els.pkgInput && pkg) {
        els.pkgInput.value = pkg;
    }
    els.forceStop.disabled = busy || !pkg;
}

function renderPackages(packages, labels) {
    els.packageList.replaceChildren();
    for (const pkg of packages) {
        const option = document.createElement('option');
        option.value = pkg;
        const label = labels.get(pkg);
        option.text = label ? `${label} — ${pkg}` : pkg;
        els.packageList.appendChild(option);
    }
    els.appCount.textContent = packages.length === 1
        ? '1 package'
        : `${packages.length} packages`;
}

async function loadPackages() {
    const type = els.includeSystem.checked ? 'all' : 'user';
    let packages = [];
    const labels = new Map();

    if (!bridge) {
        setMessage('No root WebUI bridge.', 'error');
        return;
    }

    try {
        packages = await BRIDGE.callBridgeMethod(bridge, 'pm.listPackages', [type]);
        if (packages === undefined) {
            packages = await BRIDGE.callBridgeMethod(bridge, 'listPackages', [type]);
        }
        if (packages === undefined) {
            // Single-line JSON avoids bridge output truncation that keeps
            // only the last line of multi-command output.
            const res = await runScript(['list-json', type]);
            if (res.errno !== 0) throw new Error(res.stderr.trim() || 'pm list failed');
            packages = res.stdout;
        }
        packages = BRIDGE.normalizePackages(packages);

        const infos = await BRIDGE.callBridgeMethod(bridge, 'pm.getPackagesInfo', [packages]);
        if (Array.isArray(infos)) {
            for (const info of infos) {
                if (info && info.packageName && !info.error) {
                    labels.set(info.packageName, info.appLabel || '');
                }
            }
        }

        renderPackages(packages, labels);
        setMessage(
            `Loaded ${packages.length} package${packages.length === 1 ? '' : 's'}. ` +
            'Select one or type a package name.',
            'ok'
        );
    } catch (error) {
        els.appCount.textContent = 'list unavailable';
        els.packageList.replaceChildren();
        setMessage(`Could not list packages: ${error.message || error}`, 'error');
    }
}

async function loadConfig() {
    const res = await runScript(['get']);
    if (res.errno !== 0) {
        throw new Error(res.stderr.trim() || 'get failed');
    }
    const cfg = JSON.parse(res.stdout);
    if (!cfg || cfg.error) {
        throw new Error((cfg && cfg.error) || 'invalid config response');
    }
    currentConfig = cfg;
    renderConfig(cfg);
    return cfg;
}

function setBusy(value) {
    busy = value;
    els.saveTarget.disabled = value;
    els.disableTarget.disabled = value;
    els.refreshList.disabled = value;
    els.dumpPathInput.disabled = value;
    els.forceStop.disabled = value || !currentConfig.package;
}

async function saveTarget() {
    const pkg = validatePackage(els.pkgInput.value);
    if (!pkg) {
        setMessage('Invalid package name. Use letters, numbers, underscores and dots ' +
            '(for example com.example.game).', 'error');
        els.pkgInput.focus();
        return;
    }

    const dumpPath = validateDumpPath(els.dumpPathInput.value);
    if (dumpPath === null) {
        setMessage('Invalid dump path. Use an absolute path such as ' +
            '/sdcard/Download/dump.cs, or leave empty for the default ' +
            '/data/data/<package>/files/dump.cs.', 'error');
        els.dumpPathInput.focus();
        return;
    }

    setBusy(true);
    setMessage(`Saving ${pkg}...`, 'busy');
    try {
        const res = await runScript(['set', pkg, dumpPath]);
        if (res.errno !== 0) {
            throw new Error(res.stderr.trim() || 'set failed');
        }
        await loadConfig();
        await loadPackages();
        const destination = dumpPath || `/data/data/${pkg}/files/dump.cs`;
        setMessage(`Target saved to ${pkg}. Dump: ${destination} ` +
            'Force-stop the game and cold-start it.', 'ok');
    } catch (error) {
        setMessage(`Failed to save target: ${error.message || error}`, 'error');
    } finally {
        setBusy(false);
        els.forceStop.disabled = !currentConfig.package;
    }
}

async function disableTarget() {
    if (currentConfig.enabled === false &&
        currentConfig.source !== 'default' && currentConfig.source !== 'reset') {
        setMessage('The target is already disabled.', 'warn');
        return;
    }
    if (!window.confirm(
        'Disable the current target?\n\nThe module will not inject on next app start ' +
        'until you save a target or reset to the compiled default.'
    )) {
        return;
    }

    setBusy(true);
    setMessage('Disabling target...', 'busy');
    try {
        const res = await runScript(['clear']);
        if (res.errno !== 0) {
            throw new Error(res.stderr.trim() || 'clear failed');
        }
        await loadConfig();
        setMessage('Target disabled. Force-stop the game so it stops being injected on next start.', 'ok');
    } catch (error) {
        setMessage(`Failed to disable target: ${error.message || error}`, 'error');
    } finally {
        setBusy(false);
    }
}

async function forceStopTarget() {
    const pkg = validatePackage(currentConfig.package);
    if (!pkg) {
        setMessage('No target to force-stop. Save a package first.', 'warn');
        return;
    }

    setBusy(true);
    setMessage(`Force-stopping ${pkg}...`, 'busy');
    try {
        const res = await runScript(['force-stop', pkg]);
        if (res.errno !== 0) {
            throw new Error(res.stderr.trim() || 'force-stop failed');
        }
        setMessage(`Force-stopped ${pkg}. Launch it again to apply the target and dump.`, 'ok');
    } catch (error) {
        setMessage(`Failed to force-stop: ${error.message || error}`, 'error');
    } finally {
        setBusy(false);
    }
}

function showNoBridge() {
    els.noBridge.classList.remove('hidden');
    els.pkgInput.disabled = true;
    els.dumpPathInput.disabled = true;
    els.includeSystem.disabled = true;
    els.saveTarget.disabled = true;
    els.refreshList.disabled = true;
    els.disableTarget.disabled = true;
    els.forceStop.disabled = true;

    els.manualCommands.textContent = [
        `su -c 'sh ${FALLBACK_MODULE_DIR}/webui.sh set com.example.game'`,
        `su -c 'sh ${FALLBACK_MODULE_DIR}/webui.sh set com.example.game /sdcard/Download/dump.cs'`,
        `su -c 'sh ${FALLBACK_MODULE_DIR}/webui.sh get'`,
        `su -c 'sh ${FALLBACK_MODULE_DIR}/webui.sh force-stop com.example.game'`,
        `su -c 'cat ${FALLBACK_MODULE_DIR}/config.json'`,
    ].join('\n');

    setBanner('error', 'No root WebUI bridge. Open this page from KernelSU/APatch/FolkPatch (or a compatible WebUI host on Magisk).');
    setMessage('Use the manual root commands below, or open the module WebUI from the root manager.', 'error');
}

async function refreshAll() {
    try {
        await loadConfig();
        await loadPackages();
    } catch (error) {
        setMessage(`Refresh failed: ${error.message || error}`, 'error');
    }
}

async function init() {
    els.activeConfig.textContent = FALLBACK_MODULE_DIR + '/config.json';
    els.backupConfig.textContent = FALLBACK_BACKUP_CONFIG;
    els.modulePath.textContent = FALLBACK_MODULE_DIR;

    bridge = BRIDGE ? BRIDGE.pickBridge(window) : null;
    if (!bridge) {
        showNoBridge();
        return;
    }

    if (typeof bridge.enableEdgeToEdge === 'function') {
        try {
            bridge.enableEdgeToEdge(true);
        } catch (e) {
            // Optional; the page is still usable with normal insets.
        }
    }

    els.saveTarget.addEventListener('click', () => {
        saveTarget().catch((error) => setMessage(`Failed to save target: ${error.message || error}`, 'error'));
    });
    els.disableTarget.addEventListener('click', () => {
        disableTarget().catch((error) => setMessage(`Failed to disable target: ${error.message || error}`, 'error'));
    });
    els.forceStop.addEventListener('click', () => {
        forceStopTarget().catch((error) => setMessage(`Failed to force-stop: ${error.message || error}`, 'error'));
    });
    els.refreshList.addEventListener('click', () => {
        loadPackages().catch((error) => setMessage(`Could not list packages: ${error.message || error}`, 'error'));
    });
    els.includeSystem.addEventListener('change', () => {
        loadPackages().catch((error) => setMessage(`Could not list packages: ${error.message || error}`, 'error'));
    });

    try {
        const env = await resolveEnvironment(bridge);
        moduleDir = env.moduleDir;
        backupConfig = env.backupConfig;
        els.activeConfig.textContent = moduleDir + '/config.json';
        els.backupConfig.textContent = backupConfig;
        els.modulePath.textContent = moduleDir;
        await refreshAll();
    } catch (error) {
        setBanner('error', 'Failed to load the current target.');
        setMessage(`${error.message || error}`, 'error');
    }
}

if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
} else {
    init();
}
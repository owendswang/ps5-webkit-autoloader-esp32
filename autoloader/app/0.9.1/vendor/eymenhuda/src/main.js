//#region Errors
window.onerror = function (message, source, line, column, error) {
  let msg = message;

  if (error && error.stack) {
    msg += `\n${error.stack}`;
  } else {
    msg += `\n@${source}:${line}:${column}`;
  }

  logger.error(msg);
  return true;
};

window.onunhandledrejection = function (event) {
  const err = event.reason;

  let msg = err && err.message ? err.message : String(err);

  if (err && err.stack) {
    msg += `\n${err.stack}`;
  }

  logger.error(msg);
};
//#endregion

//#region Loader
const LOAD_TIMEOUT_MS = 15000;

// Base URL for the rest of the src/ chain. Derived from where main.js itself
// was loaded from, so if index.html fell back to the GitHub Pages copy of
// main.js, its dependencies are pulled from the same origin rather than from
// the (possibly broken) host the page is served on.
const CHAIN_BASE = (function () {
  const self = document.currentScript && document.currentScript.src;
  // Strip the trailing "src/main.js" (and any query string) to get the root
  // that contains the src/ directory.
  const m = self && self.match(/^(.*\/)src\/main\.js(?:\?.*)?$/);
  return m ? m[1] : '';
})();

function load_script(src) {
  if (CHAIN_BASE && src.indexOf('://') === -1) {
    src = CHAIN_BASE + src;
  }
  return new Promise((resolve, reject) => {
    const script = document.createElement('script');
    const timer = setTimeout(() => {
      cleanup();
      reject(new Error(`Timeout loading script: ${src}`));
    }, LOAD_TIMEOUT_MS);

    function cleanup() {
      clearTimeout(timer);
      script.onload = null;
      script.onerror = null;
      script.remove();
    }

    script.async = false;
    script.src = src;
    script.onload = () => {
      cleanup();
      resolve();
    };
    script.onerror = () => {
      cleanup();
      reject(new Error(`Failed to load script: ${src}`));
    };

    document.head.appendChild(script);
  });
}
//#endregion

//#region Bootstrap
async function main() {
  await load_script('src/core.js');
  logger.init();
  mark_time('main: start');

  version.init();

  await load_script('src/firmware/supported.js');
  mark_time('load: src/firmware/supported.js');

  if (version.console !== 5) throw new Error(`Unsupported console ${version.console}`);

  // Autodetect firmware, show it under the brand, and gate on the supported list.
  const fw_supported =
    typeof SUPPORTED_FIRMWARES !== 'undefined' && SUPPORTED_FIRMWARES.indexOf(FW_VERSION) !== -1;
  show_firmware(FW_VERSION, fw_supported);

  if (!fw_supported) {
    const list =
      typeof SUPPORTED_FIRMWARES !== 'undefined' ? SUPPORTED_FIRMWARES.join(', ') : '(none)';
    logger.info(`Firmware ${FW_VERSION} is not supported by ElNino.`);
    logger.info(`Supported firmwares: ${list}.`);
    set_status('Unsupported firmware');
    return;
  }

  logger.info(`Detected PS5 firmware ${FW_VERSION} - supported.`);

  // Fetch the independent chain scripts in parallel; script.async=false keeps
  // execution in insertion order so dependencies (offsets -> calibration ->
  // impl -> arw/boot -> fontranges-entry) stay identical.
  const chainScripts = [
    `src/firmware/offsets/${FW_VERSION}.js`,
    `src/firmware/calibration/${FW_VERSION}.js`,
    'src/firmware/impl.js',
    'src/webkit/arw.js',
    'src/native/boot.fast.js',
    'src/webkit/fontranges-entry.js',
  ];
  await Promise.all(
    chainScripts.map((src) => load_script(src).then(() => mark_time(`load: ${src}`))),
  );

  if (typeof OFFSETS === 'undefined' || OFFSETS.firmware !== FW_VERSION) {
    throw new Error(`Offsets do not match firmware ${FW_VERSION}`);
  }
  if (OFFSETS.calibrated === false) {
    logger.info(`offsets: placeholder values for ${FW_VERSION}`);
  }
  if (typeof GEOMETRY === 'undefined' || GEOMETRY.firmware !== FW_VERSION) {
    throw new Error(`Calibration does not match firmware ${FW_VERSION}`);
  }
  if (!GEOMETRY.calibrated) {
    logger.info(`geometry: placeholder values for ${FW_VERSION}`);
  }
  // Native helper modules (rop.js, call.js, arena.js, userland.js) are no
  // longer loaded; the handful of boot-path helpers live in src/core.js.
  mark_time('main: scripts loaded');

  const result = await fontranges_main();
  mark_time('main: chain returned');

  try { if (window.__p12fdTrace) logger.info(`p12fd-pipe2 trace: ${window.__p12fdTrace}`); } catch (ignore_trace) {}

  if (!result.ok) {
    logger.error(`verdict: ${result.verdict}`);
    return;
  }

  show_success();
  logger.info(`pid = ${result.verdict}`);

  // Chain is done and elfldr is up on 127.0.0.1:9021. Fetch the cached
  // autoloader ELF as a Blob (avoids holding/copying an ArrayBuffer in JS)
  // and POST it with ?pipe=0 so elfldr closes the socket immediately.
  if (/(?:\?|&)(?:noautoload|nopld)=1\b/.test(window.location.search)) {
    logger.info('autoload skipped (?noautoload=1) — console stays on this page.');
    return;
  }
  const elfUrl = '../../ps5-unified-autoloader-v0.1.9-e026df9.elf';
  let elfBlob = null;
  try {
    logger.info('');
    logger.info('=== Jailbreak complete — loading PS5 Unified Autoloader... ===');
    const elfRes = await fetch(elfUrl);
    if (!elfRes.ok) throw new Error(`HTTP ${elfRes.status} loading ${elfUrl}`);
    elfBlob = await elfRes.blob();
    const head = new Uint8Array(await elfBlob.slice(0, 4).arrayBuffer());
    if (elfBlob.size < 4 || head[0] !== 0x7f || head[1] !== 0x45 || head[2] !== 0x4c || head[3] !== 0x46) {
      throw new Error(`${elfUrl} is not an ELF binary.`);
    }
    await new Promise((r) => setTimeout(r, 500));
    for (let attempt = 0; attempt < 50; attempt++) {
      try {
        const res = await fetch('http://127.0.0.1:9021/__wkal_handoff?pipe=0', {
          method: 'POST',
          mode: 'cors',
          cache: 'no-store',
          headers: { 'Content-Type': 'text/plain' },
          body: elfBlob,
        });
        const ok = res.ok;
        const status = res.status;
        if (res.body && typeof res.body.cancel === 'function') {
          await res.body.cancel().catch(() => {});
        }
        if (ok) {
          logger.info(`Loaded ${elfUrl} via elfldr (${elfBlob.size} bytes).`);
          return;
        }
        throw new Error(`elfldr returned HTTP ${status}`);
      } catch (error) {
        if (attempt + 1 >= 50) throw error;
      }
      await new Promise((r) => setTimeout(r, 200));
    }
    throw new Error('elfldr handoff timed out');
  } catch (e) {
    logger.error(`autoload handoff: ${(e && e.message) || e}`);
  } finally {
    elfBlob = null;
  }
}
//#endregion

//#region Firmware UI
// Shows the autodetected firmware under the brand line and colours it by support.
function show_firmware(fw, supported) {
  try {
    const el = document.getElementById('fw-detect');
    if (!el) return;
    el.textContent = `PS5 firmware ${fw} - ${supported ? 'supported' : 'not supported'}`;
    el.classList.remove('fw-ok', 'fw-bad');
    el.classList.add(supported ? 'fw-ok' : 'fw-bad');
    el.hidden = false;
  } catch (ignore) {}
}

// Updates the console status pill (e.g. "Ready" -> "Unsupported firmware").
function set_status(text) {
  try {
    const t = document.getElementById('status-text');
    if (t) t.textContent = text;
  } catch (ignore) {}
}

// Shown once when the chain succeeds: a success banner at the bottom (the green
// twin of the red restart banner) telling the user the jailbreak is done.
function show_success() {
  try {
    const el = document.getElementById('success-banner');
    if (el) {
      el.textContent =
        'Jailbreak complete! ElNino rode the wave all the way in - your PS5 is yours now. Go have some fun.';
      el.hidden = false;
    }
    set_status('Jailbroken');
  } catch (ignore) {}
}
//#endregion

main().catch((error) => logger.error((error && error.stack) || error));

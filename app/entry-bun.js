/* bun compile entry: embeds ui.html and the lua wasm into the exe,
   then boots the exact same server.js */
import uiPath from './ui.html' with { type: 'file' };
import wasmPath from 'wasmoon/dist/glue.wasm' with { type: 'file' };

globalThis.__MIND_WASM_PATH__ = wasmPath;
globalThis.__MIND_UI_HTML__ = await Bun.file(uiPath).text();

await import('./server.js');

// Trial: which game core file the main module loads before main(): OC4_CORE, else the game's own beside the program.
Module['dynamicLibraries'] = ['CvGameCoreDLL.wasm'];
Module['locateFile'] = (path, dir) => (path === 'CvGameCoreDLL.wasm' && process.env.OC4_CORE) || dir + path;

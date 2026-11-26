# Cobertura de C++ y Python, 2026-11-25

## C++ (medida completa, 2026-11-26, tras `test/cpp-coverage-6`)

Rama `design/fluent-v4` + `test/cpp-coverage-5` y `test/cpp-coverage-6` (2c41377b, fusionadas, sin push). Un solo comando lanza todos los programas de test C++:

`powershell -ExecutionPolicy Bypass -File source/revamped/tests/cpp/coverage.ps1 [-Out <carpeta>] [-Only uibase,bsatk,organizer,usvfs] [-KeepRuns] [-MergeOnly]`

Medido con Microsoft.CodeCoverage.Console (VS BuildTools). Entran: 12 tests de uibase, bsatk_reader_test, los 19 tests de `organizer/` (el script antiguo solo corria 15; faltaban downloadrules, installslots, modrules, pluginorder) y las 7 suites de usvfs (tvfs, shared, benaphore, thooklib, tinjectlib, usvfs_test_runner, usvfs_global_test_runner; x64, compilado con CMake en una copia de `source/usvfs` a `/Od` y sin `/pathmap`, todas las exe y `usvfs_x64.dll` instrumentadas; el runner sigue los procesos hijo e inyectados). Con ayuda de `D:/mo2build/usv-copy` solo se toman los logs de referencia.

### Cifras por modulo (lineas cubiertas / instrumentadas)

| Modulo | Cubiertas/total | % | Ficheros | Lineas sin cubrir |
|---|---|---|---|---|
| usvfs (`source/usvfs/src`) | 5.753/5.877 (antes 4.125/6.288, 65,6 %) | **97,9 %** | 46 | 124 (330 lineas excluidas con motivo, 117 grupos; ver "usvfs, 2026-11-26" abajo) |
| uibase (`uibase/src`) | 2.869/4.263 | 67,3 % | 51 | 1.394 |
| uibase, logica (todo menos widgets) | 2.667/2.667 | **100 %** | 32 | 0 (6 lineas excluidas con motivo) |
| uibase, 19 ficheros de widgets y dialogos | 202/1.596 | 12,7 % | 19 | 1.394 |
| bsatk (`bsatk/src`) | 1.280/1.280 | **100 %** | 11 | 0 (29 lineas excluidas con motivo) |
| organizer, solo ficheros que algun test compila | 5.253/5.253 | **100 %** | 28 (4 solo cabecera) | 0 (50 lineas excluidas con motivo) |
| organizer, TODO el codigo (los .cpp sin test cuentan 0 %) | 5.253/~83.627 | ~6,3 % | +187 .cpp sin compilar | ~78.374 (estimado) |
| Todo el C++ propio | 13.527/~95.458 | ~14,2 % | | ~81.931 |

Las lineas excluidas salen de las cuentas de cubiertas y de totales (antes: bsatk 960/1.356 = 70,8 %, organizer con test 4.933/5.302 = 93,0 %). Cada una lleva en el codigo `// cov-exclude: motivo` (o `cov-exclude-begin` / `cov-exclude-end`); `coverage_report.py` las lista con el motivo en `<Out>/excluded-lines.tsv`. Una linea marcada que algun test si ejecuta cuenta como cubierta. Ademas el informe excluye solo, con su motivo, las lineas que el compilador pone despues de la ultima de un fichero (destructores de estaticos, corren al salir).

La estimacion de los .cpp sin compilar es sus lineas no vacias y sin comentarios x 0,721 (relacion instrumentadas/no vacias medida en los .cpp que si se compilan). No incluye cabeceras que ningun test incluye (casi todo declaraciones). Los modulos con test salen exactos.

Excluido: boost, fmt, spdlog, Qt, SDK de Windows, STL, gtest/gmock, asmjit, udis86, zlib, lz4 (591 ficheros que aparecen en los datos, fuera de las cuatro carpetas `src`); los propios programas de test (55 ficheros, estan fuera de `src`); ficheros generados (moc_*, mocs_compilation*, ui_*, qrc_*, *.moc; no estan bajo `src`, el script los descarta si aparecen); `pch.cpp`; el resto de `modorganizer_super` (plugins de juegos, instaladores, etc.), que no tiene tests C++. Las lineas que cuentan varios binarios se cuentan una vez, cubiertas si alguno las ejecuto.

Ranking completo (cada fichero con lineas sin cubrir, con los rangos exactos de lineas): `cobertura-cpp-2026-11-25-ficheros.tsv` (287 ficheros). El script lo escribe en `<Out>/uncovered-files.tsv`.

`pluginorder_test` (linea 302) fallaba con 167 de 168: la comprobacion estaba mal, no el codigo. `batchTarget` es de semantica de arrastre: soltar C.esp (prioridad 2) en el 3, justo detras de si mismo, la deja donde esta (2, uno menos porque baja); el test esperaba 3. Corregido el test (97a9eb9a) y anadido el caso de subir (D.esp soltado en 2 se queda en 2); ahora 170 de 170. No hubo que recompilar ModOrganizer.exe. Con x64 solo corre 1 de los 4 casos de `usvfs_test_runner` (`basic_x64`); `basic_x86`, `basic_ops32_x64` y `basic_ops64_x86` piden un build de 32 bits y estan filtrados.

### Mayores huecos por modulo

| Modulo | Ficheros con mas lineas sin cubrir |
|---|---|
| usvfs | dirlisting.cpp 35, maptracker.h 27, tree_container.h 15, ttrampolinepool.cpp 11, kernel32.cpp 7, winapi.cpp 6, sharedparameters.cpp 6, wildcard.cpp 4, ntdll.cpp 4, hookcontext.cpp 3 (resto 2 o 1); antes kernel32 668, usvfs.cpp 259, hooklib 154, winapi.cpp 135, ntdll 116 |
| uibase | solo widgets (la logica esta al 100 %): filterwidget.cpp 419, textviewer.cpp 223, tutorialcontrol.cpp 216, report.cpp 123, questionboxmemory.cpp 94, finddialog.cpp 75, sortabletreewidget.cpp 59, expanderwidget.cpp 53, tutorialmanager.cpp 47, widgetutility.cpp 29, lineeditclear.cpp 21, linklabel.cpp 14, tutorabledialog.cpp 10, eventfilter.cpp 5 |
| bsatk | ninguno (100 %) |
| organizer (con test) | ninguno (100 %) |
| organizer (sin test) | mainwindow.cpp ~5.086, collectionsession ~2.950, organizercore ~2.110, downloadmanager ~2.080, instancemanagerdialog ~1.643, settings ~1.632, createinstancedialogpages ~1.534, wabbajackdownloads ~1.498, wabbajackdialog ~1.337, modlistview ~1.328, modlistviewactions ~1.294, pluginlist ~1.279 |

### usvfs, 2026-11-26 (rama `worktree-agent-a768267bb8d33bebf`, sin push)

65,6 % -> **97,9 %** (5.753 de 5.877 lineas; 4.125/6.288 antes). Todas las suites pasan (tvfs 24, shared 27, benaphore 7, thooklib 17, tinjectlib 9, usvfs_test_runner 1, usvfs_global_test_runner 14).

Como: un proceso hijo enganchado (`usvfs_global_test`, grupos `ApiSurfaceTest`, `CrossDriveTest`, `ModuleAndListingTest`, `InitOptionsTest`, `RemappedProgramTest`) llama de verdad a las variantes A y W de kernel32, a NtCreateFile / NtQueryDirectoryFile / NtQueryObject nativos, a mover entre discos, a CreateProcess y a la carga de DLL; el controlador (`usvfs_global_test_runner`) llama a la API exportada (enlaces, `usvfsVirtualLinkDirectoriesStatic`, volcados, parametros, listas de procesos, minidumps); `thooklib_test` engancha codigo sintetico (salto corto a largo, salto por rip, salto largo, codigo normal, rechazos, 120 enganches seguidos); `shared_test` prueba winapi, cadenas, rutas, comodines, arbol y logger de memoria compartida; `benaphore_test` espera 32 s a un propietario que no suelta.

Errores reales encontrados y arreglados (cada uno en su commit):
- `CreateFile(CREATE_NEW)` sobre un fichero que solo tiene un mod creaba un fichero vacio en la carpeta real y devolvia exito (ntdll.cpp).
- `MoveFileExW` entre discos (los hooks lo convierten en uno) no llevaba `MOVEFILE_COPY_ALLOWED` y fallaba; MoveFileW y MoveFileWithProgressW si lo ponen.
- `RemoveHook` de un enganche rip-indirecto devolvia a la variable la direccion de la propia funcion: bucle infinito de saltos.
- Un `jmp` directo se tomaba por `jmp [rip+x]` si la instruccion anterior desensamblada tenia base RIP (operando sin limpiar).
- winapi: el constructor de procesos nunca cerraba el extremo de escritura de la tuberia de stdout y `readStdout` no daba el fin de tuberia como eof.
- ntdll: NtCreateFile guardaba la ruta de busqueda de una carpeta con `FileAttributes & FILE_OPEN_FOR_BACKUP_INTENT` (es una opcion de la llamada).
Anotado sin arreglar: `CreateDirectory("data\\mod.txt\\x")` (el padre es un fichero) crea carpetas en overwrite y devuelve exito; `DeterminePreamble` compara punteros de operandos, asi que el parche "mov edi, edi" (32 bits) nunca se reconoce.

Codigo muerto quitado: `getBinaryName`, `HookManager::instance/detour/removeHook/installStub/logStub`, helpers de ntdll sin uso, `InjectDLLRemoteThread`, `printBuffer`, `isRelativeJump`, `registerDelayed`, `SharedParameters::userCount`, dos bloques `if (false && ...)`.

Excluidas con motivo: 330 lineas en 117 grupos (lista en `excluded-lines.tsv`): usvfs.cpp 86 (OOM al enlazar y listar, depurador, VEH dentro de usvfs, reintentos del hilo), kernel32.cpp 60 (guardas de reentrada que piden anidar hooks del mismo grupo; `HookCallContext` no se exporta, codigos de error de SHFileOperation, fallos de inyeccion), hooklib.cpp 40 (parche hot-patch inalcanzable, fallos de VirtualProtect), inject.cpp 21 (proxy de 32 bits, no esta en este build x64), dirlisting.cpp 17 (comparador manual solo para Wine), ntdll.cpp 16, tree_container.h 13 (carreras entre procesos, memoria agotada), ttrampolinepool 10, injectlib 9, winapi.cpp 8, hookmanager 8, shmlogger 8, hookcontext 7, loghelpers 8, el resto 3 o menos.

Sin cubrir (124, no excluidas porque se podrian probar con mas esfuerzo): dirlisting.cpp 35 (registros pendientes con buffers pequenos, carpeta de la que se borra el origen), maptracker.h 27 (carpetas falsas, errores de rutas), tree_container.h 15, ttrampolinepool.cpp 11 (la reserva de paginas nuevas no se ve ejecutada), kernel32.cpp 7 (cambiar de carpeta con el programa remapeado), winapi.cpp 6, sharedparameters.cpp 6, wildcard 4, ntdll 4, hookcontext 3, shmlogger 2, usvfs.cpp 2, directory_tree 1, hookmanager 1.

### Orden propuesto para llegar al 100 %

Tamanos en lineas sin cubrir; "~" = estimado. Cada modulo termina con una lista de lo que no se puede cubrir de forma honesta (caminos defensivos, fallos de Win32), no con cobertura falsa.

| # | Modulo | Lineas | Que hace falta |
|---|---|---|---|
| 1 | bsatk | hecho | 145 casos (antes 99), 100 %. |
| 2 | organizer, ficheros que ya tienen test | hecho | 100 %, ver abajo. |
| 3 | uibase, logica pura (utility, ifiletree, executableinfo, pluginrequirements, taskprogressmanager, json, log, versioninfo, safewritefile, delayedfilewriter, steamutility, registry...) | hecho | 100 %, ver abajo. report.cpp no tiene parte sin widgets: es todo QMessageBox/QDialog y va con los widgets. |
| 4 | usvfs | 124 (casi hecho, 97,9 %) | Hecho con un proceso hijo enganchado que llama de verdad a los hooks (`ApiSurfaceTest` y compania en `usvfs_global_test`), llamadas a la API exportada desde el controlador, codigo sintetico para hooklib y pruebas directas de winapi/utilidades; ver abajo. Quedan 124 lineas de dirlisting (buffers pequenos), maptracker, tree_container, ttrampolinepool y poco mas. |
| 5 | organizer, logica sin GUI de dependencias ligeras (installslots, downloadrules, categories, executableslist, directoryrefresher, shared/*, env*, commandline, moshortcut, filerenamer, multiprocess...) | ~6.400 | QtCore y ficheros temporales. Parte ya es "other" del TSV (pluginlist, downloadlist, pluginlistsortproxy, modinfo*). Los modelos con `QAbstractItemModelTester`. |
| 6 | organizer, nucleo atado a OrganizerCore / red / Win32 (collectionsession 2.950, downloadmanager 2.080, settings 1.632, wabbajack* ~4.900, nolvus ~1.700, installationmanager 1.073, nexusinterface 1.089, profile 908, processrunner 731, spawn 665, loot 538, instancemanager 675, plugincontainer 832, moapplication 1.168, main 553...) | ~29.700 | Hay que EXTRAER la logica de OrganizerCore/MainWindow a clases testables (el plan ya dice: colecciones, import, rootcopy, descargas, instalacion, listas de plugins y mods primero), con servidor HTTP local falso para Nexus/descargas y QSettings en carpeta temporal. Es el mayor trabajo con diferencia. |
| 7 | uibase, widgets (filterwidget 419, textviewer 223, tutorialcontrol 216, questionboxmemory 97, finddialog 75, expanderwidget, sortabletreewidget...) | ~1.800 | QApplication con plataforma offscreen y llamar a slots/senales; sin ventana visible. |
| 8 | organizer, GUI (mainwindow ~5.100 y ~38.000 de dialogos, fluent*, pestanas de modinfo, ajustes, vistas) | ~43.000 | QApplication offscreen y probar slots/señales como se hizo en Python con los manejadores de ventana. MainWindow y los dialogos que reciben OrganizerCore necesitan antes una interfaz (fake) de OrganizerCore. Lo que solo es pintura (paintEvent, animaciones, estilos QSS) no se cubre por lineas: se lista como excluido y lo cubren las capturas y las pruebas manuales. |

Los puntos 1-4 (~3.800 lineas) son abordables en pocas sesiones. Los puntos 6 y 8 (~73.000 lineas estimadas) son el 87 % de lo que falta y piden extraer logica antes de poder probarla; conviene decidir con el usuario que parte de la GUI se acepta como excluida con motivo escrito.

### Hecho en `test/cpp-coverage-5`

**bsatk, 100 %** (`bsatk_reader_test` pasa de 99 a 145 casos): escritura (`Archive::write` leyendo y reescribiendo BSA 103/104, archivos nuevos desde ficheros sueltos con las nueve banderas de extension, ids de todos los tipos, tipo invalido, destino imposible, fichero de origen borrado), tablas de Morrowind (varios ficheros, nombres hacia atras, de mas de 1024, cortados, tablas fuera del fichero), cabeceras DDS de 19 formatos DXGI (mas cubemap y versiones 7 y 8 de BA2), texturas sin chunks o con chunks que suman mas de 4 GB, ficheros vacios, archivos cortados *despues* de abrirlos (todas las formas de extraer), ficheros que no existen o no son archivos, `BString`/`ZString` en longitudes limite. Codigo muerto eliminado: `collectFolderNames`, `collectFileNames`, `countCharacters` (privados, nadie los llamaba) y la rama de texturas de `extractDirect` (`extract()` ya manda las texturas a `extractCompressed`).

**organizer, ficheros que ya tienen test, 100 %** (de 4.933/5.302): pluginorder (empates por nombre), bbcode (etiqueta que no casa), CSV, OAuth de Nexus (`httpResponse` 400/405, numeros como texto, JWT sin objeto o sin `exp`, cabeceras que no son Host, cabecera de mas de 16 KB, objetivo invalido), colecciones (bzip2 hecho simbolo a simbolo con `crafted()` y cortado en cada bit; run demasiado larga, bloque demasiado largo, limite de salida al final), nombres de carpeta, grupos de descargas, Wabbajack (hash por trozos, `LowPriority`, `copyFile`/`hashFile` con ficheros bloqueados y cancelados, cabeceras y comandos de parche OctoDiff dañados, ruta BSDIFF40, fallos de la fusion, rutas de instalacion), rootlaunch (DLL de ayuda y precargas, ReShade y NVHR, exe con SteamStub, cargadores y lanzadores ejecutados desde Root; fixtures nuevos `dxgi.dll`, `game2.exe`, `noexport.dll`), rootcopy (carpetas de estado y de juego imposibles, ficheros de solo lectura, fallos de copia y de copia de seguridad, manifiesto retenido por otro programa, fallos al resolver conflictos y al restaurar, PE hechos a mano), importpatch (proceso de 32 bits con fixtures x86 `build_x86.cmd`, cabeceras de imagen dañadas en un proceso vivo, rutas cortas 8.3), mergestaging y testerevents (ficheros retenidos, rotacion, limites, deshacer con fallos). Los fallos de disco se provocan con ficheros abiertos sin compartir borrado, bytes bloqueados con `LockFile`, carpetas donde va un fichero y un hilo vigilante que toma un fichero en cuanto aparece; no se simula nada dentro del codigo.

### Hecho en `test/cpp-coverage-6`: uibase, logica, 100 %

Doce programas de test de uibase (seis nuevos: `test_ifiletree`, `test_shell`, `test_json`, `test_logic`, `test_files`, `test_gui`; `test_log` ampliado). De 1.420/4.159 a 2.869/4.263 en todo uibase y 2.667/2.667 (100 %) en la logica. Casos: `IFileTree` con un arbol en memoria cuyos ganchos pueden vetar sustituir/insertar/borrar y crear ficheros o carpetas por nombre (453 comprobaciones: nombres sin distinguir mayusculas, `.` y `..`, politicas de insercion, fusion con mapa de sobrescrituras, poblacion perezosa ordenada y sin ordenar, iteradores, ganchos por defecto); `utility.cpp` (tabla de errores de SHFileOperation, todo lo que lanzaria `Open`/`Execute`/`Explore` con la llamada de Win32 sustituida, un manejador de URL propio ejecutado de verdad, cajas de mensaje cerradas por un hilo vigilante, ficheros y carpetas bloqueados, destino que existe, `SHFileOperation` con argumentos que no cuadran, lectores sobre ficheros que no se pueden leer, UTF-16BE sin marca y UTF-8 con un cero perdido); `json.cpp` (compilado dentro del test porque `QtJson` no se exporta: todos los tipos en los dos sentidos, todas las escapes, numeros que no caben, limite de anidacion 512); `ExecutableInfo`, requisitos de plugin contra dobles generados de `IOrganizer`/`IPluginGame`/`IPluginDiagnose` (`test_fakes.h`), toda la tabla de `errorCodeName` leida de `errorcodes.cpp` (ordenada y exacta), versiones (esquemas numeros+letras y fecha, orden de nuestras betas `1.1.0-beta.N` y de `-dev.N`); `SafeWriteFile`, `DelayedFileWriter`, `findSteamGame` (el `HKEY_CURRENT_USER` del proceso redirigido a una clave privada con `RegOverridePredefKey`: nunca se toca el Steam del usuario), `WriteRegistryValue` y su pregunta de fichero de solo lectura contestada pulsando los botones desde un temporizador; progreso de la barra de tareas, propietario de las operaciones del shell, `deleteChildWidgets`, `iconForExecutable`. Todo en el escritorio privado; ni MO2 ni juegos.

Dos ayudas de prueba nuevas en `shell::details` de utility.h, sin cambiar el comportamiento: `setShellExecute` (sustituye `ShellExecuteExW`) y `translateShellError`. `coverage.ps1` y `uibase/run.ps1` incluyen los seis programas nuevos (y `game_features` y QtNetwork en las rutas).

Codigo muerto eliminado: el parametro `silent` de `shellOp` (nadie lo pasaba), los tres `if (intval < 0)` de `localizedTimeRemaining` (`remaining` no tiene signo), la rama `canConvert<long>` de `json.cpp` (marcada "never executed"; `qlonglong` la tapa), el `return` final de `parseObject` (el bucle solo sale con `return`) y el `try/catch` de `Logger::setFile` (`createFileSink` ya atrapa esa excepcion).

### Errores reales corregidos en uibase (cada uno con su test)

- `IFileTree`: `detach()` de la ultima entrada devolvia false aunque la quitaba (`erase` devuelve `end()` tambien al quitar la ultima); `mergeTree` con una carpeta contra un fichero del mismo nombre borraba la entrada nueva en vez de la vieja (`dstIt <= conflictIt`); un fallo de fusion en una carpeta anidada se sumaba al contador en vez de fallar la fusion; `..` en `createTree` subia desde la raiz y no desde la carpeta en la que se estaba (`addDirectory("a/../b")`, `addFile("x/y/../f")`); `pathTo(entry, sep)` ignoraba el separador; el `operator++(int)` del iterador se llamaba a si mismo sin fin; `insert` con un `beforeInsert` que dice no desreferenciaba `end()` y ademas sacaba la entrada de su arbol de origen, y con un arbol de origen que no puede soltarla la dejaba en los dos; `insert` con fusion fallida dejaba el origen a medias; `move` no devolvia el nombre a la entrada cuando no se podia crear la carpeta; `addFile("")` leia fuera de rango, `addFile` y `move` aceptaban `.` y `..` como nombres, y reemplazar un fichero cuyo `detach` falla dejaba dos con el mismo nombre.
- `json.cpp`: los dobles perdian cifras (`QByteArray::number` con 6 digitos: 1234567.5 pasaba a 1.23457e+06) y los `float` pasaban por la rama de enteros y perdian la fraccion; un numero con exponente y sin punto (`1e5`) se leia como texto; una escape `u` con digitos que no son hexadecimales (con signo, con espacio) daba un NUL en vez de fallar la lectura.
- `utility.cpp`: las operaciones de shell (`shellDelete`, `shellCopy`..., y con ellas `SafeWriteFile::commit`) se caian en un proceso con `QCoreApplication` y sin `QApplication` (las funciones de widgets se usaban sin comprobarlo).
- `errorCodeName`: para un codigo que no esta en la tabla devolvia el nombre del siguiente (`lower_bound` sin comprobar la igualdad).
- `ModRepositoryFileInfo`: el constructor de copia perdia `newestVersion`, `nexusKey`, `nexusExpires`, `nexusDownloadUser`, `fileName` y `fileTime` (lo usa `DownloadManager`), y el otro constructor dejaba `nexusExpires` y `nexusDownloadUser` sin inicializar.
- `VersionInfo`: una version de fecha con fecha imposible (`d2023.13.40`) tenia texto vacio; las versiones cuyo resto acaba en numeros se ordenaban como texto (`-dev.10` antes de `-dev.3`), ahora los numeros del texto se comparan como numeros.
- `TaskProgressManager`: dividia por cero con una tarea de tamano 0, `forgetMe` no tomaba el cerrojo, y buscaba la ventana principal sin `QApplication`.

### Lineas excluidas de uibase (6; motivo en el codigo y en `excluded-lines.tsv`)

| Fichero | Lineas | Motivo |
|---|---|---|
| log.cpp | 1 | el `return` de la guarda contra registrar desde un callback: el `dist_sink` de delante tiene su propio mutex tomado y `std::mutex` rechaza la segunda toma antes ("resource deadlock would occur", se ve en el test) |
| log.cpp | 1 | el `else` de `formatted.size() < 2` en el sumidero de callbacks: el patron siempre termina en el fin de linea de spdlog, la salida nunca es mas corta que 2 caracteres |
| log.cpp | 1 | `createFileSink` con tipo `None`: `setFile` nunca lo pide |
| log.cpp | 2 | el `catch (...)` de `doLogImpl` y su llave: `spdlog::logger::log` atrapa lo que lanzan sus sumideros, solo queda quedarse sin memoria |
| safewritefile.cpp | 1 | la llave que el compilador pone tras un `throw` |

### Ficheros de widgets que quedan (no es logica; 202/1.596 cubiertas por casualidad)

filterwidget.cpp/.h (1/422), textviewer.cpp (0/223), tutorialcontrol.cpp (0/216), report.cpp (194/317: `reportError`, `criticalOnTop`, `TaskDialog`, lo que ejecuta la pregunta de solo lectura de los tests), questionboxmemory.cpp (7/101), finddialog.cpp (0/75), sortabletreewidget.cpp (0/59), expanderwidget.cpp/.h (0/54), tutorialmanager.cpp (0/47), widgetutility.cpp (0/29), lineeditclear.cpp/.h (0/22), linklabel.cpp/.h (0/15), tutorabledialog.cpp (0/10), eventfilter.cpp/.h (0/6). Siguiente paso del punto 7: QApplication con plataforma offscreen (o el escritorio privado) y llamar a slots y senales.

### Errores reales corregidos en bsatk y organizer (cada uno con su test)

- bsatk `writeBString`: un nombre de 255 o mas caracteres escribia una longitud de 0 y los caracteres siguientes (cabecera de carpeta rota); ahora escribe 254 y el terminador.
- bsatk `Folder::addFolder(nombre)`: dejaba el hash de la carpeta en 0; ahora el de su ruta.
- bsatk `Archive::write`: ignoraba el error de un fichero de origen que ya no estaba y devolvia `ERROR_NONE` con un archivo sin ese fichero.
- bsatk `Archive::createFile(.., compressed=true)`: escribia un registro que decia zlib sobre bytes sin comprimir (archivo ilegible); los datos se copian tal cual, asi que el registro lo dice.
- bsatk `extractCompressed`: chunks de textura (guardados o zlib), registros LZ4 y zlib leidos sin comprobar lectura corta; un archivo cortado despues de abrirse escribia memoria sin inicializar. Ahora error.
- `coverage.ps1`: con una sola suite (`-Only bsatk`) el `.coverage` unico se pasaba como cadena y el informe salia vacio.
- Ninguno en `pluginorder` (era el test), ni en el resto de organizer: los fallos de disco y de proceso estaban bien tratados.
- Mejora, no error: `CSVBuilder::setLineBreak` (el enum de saltos de linea existia y nada lo ponia).

### Lineas excluidas de bsatk y organizer (79; motivo en el codigo y en `excluded-lines.tsv`)

| Fichero | Lineas | Motivo |
|---|---|---|
| bsaarchive.cpp | 1 | `pathForMessage` solo se llama con el nombre de un archivo que abrio, nunca vacio |
| bsaarchive.cpp | 2 | la llave y el `else` que el compilador pone detras de un `throw`, que no se ejecutan |
| bsaarchive.cpp | 1 | el presupuesto de registros (`setFileRecordBudget`) ya rechaza antes cualquier carpeta que pase de la cuenta de la cabecera |
| bsaarchive.cpp, bsafile.cpp | 10 | los `catch (ios_base::failure)` (read, write, `File::writeData`): el flujo solo lanza con `badbit`, error del propio disco |
| bsaarchive.cpp | 2 | `inflateInit2` solo falla por falta de memoria |
| bsaarchive.cpp | 1 | `totalSize` es la suma de esos mismos chunks: ninguno puede pasar de lo que queda |
| bsaarchive.cpp | 11 | `decompress()` atrapa sus errores; solo una excepcion de falta de memoria llega a esos `catch` |
| bsaarchive.cpp | 1 | la escritura falla tras abrir el fichero (disco lleno) |
| bbcode.cpp | 4 | color es la unica etiqueta con reemplazo vacio; el `else` y la llave posteriores a un `return` |
| collectionfiles.cpp | 1 | un codigo hasta `limit[len]` siempre tiene indice dentro de los simbolos de su longitud |
| csvbuilder.cpp | 2 | el `else` tras un `throw`; `writeRow` es el unico que llama a `writeData` y pasa `check = false` |
| downloadurl.cpp | 1 | un nombre que casa con `\S+` nunca decodifica a nada: el bucle no da otra vuelta |
| importpatch.cpp | 21 | `NtQueryInformationProcess` siempre esta en ntdll; un proceso que `IsWow64Process` dice de 32 bits tiene PEB de 32 bits legible; el PEB de un proceso con derechos de consulta y lectura existe y se lee; `VirtualQueryEx` solo falla pasado el espacio de usuario; la memoria recien reservada con lectura y escritura y la pagina de la cabecera (dentro de la que se leyo) no pueden fallar al escribirse o desproteger |
| mergestaging.cpp | 1 | escribir en un fichero recien abierto solo falla con el disco lleno |
| modrules.cpp | 2 | la comprobacion anterior ya rechaza todo nombre cuyo trozo antes del primer punto sea un dispositivo una vez limpiado, y el del nombre limpio es el mismo trozo |
| nexusoauthcore.cpp | 1 | `RedirectPath` es la constante `"/"`; esa rama es para el dia que cambie |
| rootcopy.cpp | 4 | `QFile::map` de un fichero recien leido solo falla sin memoria; la identidad de un fichero que se acaba de hashear; abrir el temporal de `QSaveFile` en una carpeta recien creada; los destructores de estaticos tras la ultima linea |
| rootlaunch.cpp | 3 | `cachedPe`/`cachedMentions` solo se llaman desde `plan()`, que ya puso la cache; `modName` recibe siempre la raiz de una entrada recien encontrada |
| wabbajackfiles.cpp | 9 | `getChar` justo despues de `atEnd()`; escritura al temporal recien abierto (disco lleno); `applyPatch` deja un fichero o falla; la ruta limpia de `installPath` no puede salir de la carpeta ni empezar por la de estado |
| wabbajackhash.cpp | 1 | el `flush` de un `QFile` sin buffer no puede fallar |

Lo que NO esta cubierto aunque se pueda alcanzar: nada en bsatk ni en los ficheros de organizer con test. `wabbajackfiles.cpp` (cancelacion al final de una fusion, fallo al hashear el fichero fusionado) se prueba con un hilo vigilante que carrera contra la fusion: la linea concreta que toca depende del momento, pero las dos salidas quedan comprobadas.

## Python (`coverage_py.py`, runtime por defecto)

Ramas `test/py-coverage-3` y `test/py-coverage-4` (fusionadas en `design/fluent-v4`). Todas las suites pasan. `coverage_py.py` ahora imprime dos cifras: sentencias importadas y total real (los ficheros que ningun test importa cuentan como sin cubrir).

| | Antes | Despues |
|---|---|---|
| Sentencias importadas | 20.882/23.813 = 87,7 % | 27.873/27.873 = **100 %** |
| Total real (con ficheros nunca importados) | 20.882/27.856 = 75,0 % | 27.873/27.873 = **100 %** |

Ya no queda ningun fichero sin importar ni por debajo del 100 %. Suite nueva: `tests/dds/` (DDSPreview, DDS/*, revamped_fluent); los tests de FNIS, pyCfg, instalador del wizard e Information van en `tests/revamped_ui/`; los de juegos de terceros en `tests/basic_games/`. La ultima tanda (`test/py-coverage-4`) cubrio los manejadores de ventana y las ramas de OSError de Elden Ring llamando a los slots, emitiendo las senales de los botones y simulando errores con `mock`.

### Errores reales corregidos (cada uno con su test)

- basic_games: `createPlugins` tras un modulo que no importa (nombre sin asignar o juegos repetidos); `user_*.ini` de EA Desktop leido con la pagina de codigos; una lista vacia en un comprobador de mods casaba con todo (`delete=[]` borraba todo); una partida ilegible vaciaba la lista (Blade & Sorcery, Witcher 1, Darkest Dungeon, Stalker); recursion infinita en Subnautica con `BepInExPack_Subnautica`; `qWarning` con ruta acentuada (Subnautica); Flight Simulator sin `UserCfg.opt`; XRNET de Stalker; Stalker con fichero que no es partida; Kerbal buscaba la imagen dentro de la partida; Master Duel sin carpetas; Darkest Dungeon sin `userdata` y JSON con pagina de codigos; Dark Messiah sin `.tga`; Black & White 2 con relleno NUL; GTA DE y Kingdom Come con `mkdir` sin padres.
- DDS: `firstBit` leia el bit mas alto; conversor de 3-4 bytes con buffer corto y multiplicador de 16 bits; `getGLFormat` no pasaba `usedBitCounts`; codigos desconocidos daban `UnboundLocalError`.
- Wizard `utils.py`: `setGS`/`SetNumericGameSetting` escritos con "to"; al fusionar se perdian todos los ajustes salvo el ultimo; `pyCfg.py` reescribia INI UTF-8 con la pagina de codigos.
- Elden Ring checker: `_merge_package_folder` perdia los ficheros de paquetes con carpetas repetidas (`Mod/Mod/...`).
- La ultima tanda no encontro errores nuevos.

### Pragmas (`# pragma: no cover`, 30 lineas)

- game_blackandwhite2.py:135: `parent != root` no ocurre, las entradas de un arbol son hijas directas.
- DDSFile.py:179, 190, 201: workaround `noDSA`, constante False desde MO 2.5.0.
- DDSDefinitions.py:765: `compressed` siempre False en esa rama.
- DDSPreview.py:21: import de `TYPE_CHECKING`.
- installer_wizard/installer.py:279: `_getWizardArchiveBase` solo devuelve carpetas con wizard.txt.
- baldursgate3/lslib.py:491: segunda guarda tras comprobaciones que ya excluyen rutas absolutas.
- eldenring/checker.py:1582, 1585: cubiertas antes por payload_directories y la extension soportada.
- eldenring/forced_loads.py:743, 857: sin enlaces dos nombres no dan un fichero; rutas siempre bajo carpetas DLL.
- eldenring/native_profile.py:244, 247, 265, 326, 505, 510: el parser ya construye dicts/bools/funciones.
- eldenring/recovery.py:22: `msvcrt` siempre importa en Windows.
- eldenring_mo2_tools/save_isolation.py:3388, 3425, 3480, 3560: `relative_to` no falla, modo global ya devuelto, rama no Windows (x2).
- eldenring_mo2_tools/save_isolation.py:1504: la carpeta de cada cuenta se crea justo antes con las copias preparadas.
- eldenring_mo2_tools/native_profile_tool.py:1298: los desplazamientos no tienen signo y ninguna lectura pasa de 64 KiB.
- installer_wizard/dialog.py:282, 357, 880: tipos de pagina que no existen.
- mo2_revamped_tester/dialog.py:33: MO2 siempre incluye el modulo.

### Queda

Nada por cubrir en Python. La suite de DDSView usa clases OpenGL simuladas: no se probo contra una GPU real.

## Cobertura manual de ventanas (26-11)

Los tests automáticos llegan poco a las ventanas de organizer, así que se mide también un recorrido manual. Ese recorrido va en una columna propia y no se mezcla con lo automático.

- **Compilación instrumentada:** `C:\MO2 Revamped-Cov`. Se rehace con `D:\mo2build\scripts\build-cov-gui`.
- **Guía:** `prueba-cobertura-ventanas.md`.
- **Lista de ventanas:** `cobertura-ventanas-lista.md`, 55 ventanas y paneles con 798 elementos. La genera `source/revamped/tests/cpp/gui_walk/gui_walk.py checklist`.
- **Registro del modo tester:** nuevo `testeruitrace.cpp`. Con el modo tester activo, escribe en `Tester/ui-trace.jsonl` cada ventana o menú que se abre y cada botón, acción, lista o pestaña que se usa.
- **Informe:** `gui_walk.py report --cobertura <recorrido> --auto <coverage.ps1> --trace ui-trace.jsonl`. Saca `faltan.md` con las columnas:
  - **Manual**
  - **Automático**
  - **Juntos**

  Las da por ventana y por fichero, y añade las funciones y opciones sin ejecutar y las ventanas que no se abrieron.

| Medida | Manual | Automático | Juntos |
|---|---|---|---|
| organizer, GUI | pendiente del primer recorrido | ~0 % (sin tests de ventanas aún) | — |

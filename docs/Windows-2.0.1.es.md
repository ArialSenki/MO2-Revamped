# MO2 Revamped 2.0.1 para Windows x64

[English](Windows-2.0.1.md) · [Descargar](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.1) · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files)

Si usas la 2.0.0, te recomiendo actualizar. Este parche añade comprobaciones de seguridad al instalar MO2 y los mods, ayuda a recuperar categorías de Nexus y mantiene juntas las partidas y sus archivos asociados al transferirlas.

## Seguridad e instalación

- **Instalador de Windows.** Comprueba los archivos que copia y el desinstalador que abre. Si no puede confirmar que usas la cuenta de la sesión de Windows, detiene la migración de datos. Para migrar, usa la misma cuenta al conceder permisos de administrador.
- **Cambios locales.** Si desinstalas y conservas tus datos, el instalador puede recuperar una edición local de la última actualización sin iniciar una migración. Comprueba la huella de la copia y respeta cualquier edición distinta que ya tengas guardada.
- **Instalación de mods.** MO2 te pide permiso antes de ejecutar un script FOMOD en C#, también dentro de una colección. Pulsar Intro al escribir el nombre del mod ya no ejecuta el script. Acepta solo si confías en el autor.
- **Archivos y complementos.** MO2 comprueba las rutas de extracción y mejora la lectura de textos de archivos ESP. Si 7-Zip no puede abrir un archivo y decides usar WinRAR, necesitas la versión 7.13 o posterior.
- **Wabbajack.** Puedes descargar directamente desde Nexus y Wabbajack. Haz doble clic en los demás enlaces compatibles para abrirlos en el navegador. Guarda el archivo en la carpeta de descargas para que MO2 compruebe su huella.

## Categorías, colecciones y partidas

- **Nexus y colecciones.** La asignación automática puede recuperar categorías que faltan a partir de los datos de la descarga correspondiente. Las subcategorías seleccionadas, como Overhauls, siguen visibles. Si vuelves a marcar un mod omitido en el resumen, puedes continuar la colección.
- **Perfiles y partidas.** Al copiar un perfil conservas los últimos ajustes. Antes de transferir una partida, MO2 comprueba si hay conflictos y trata juntos la partida y los archivos asociados, como `.ess` y `.skse` en Skyrim.

## Actualizar o volver atrás

Guarda una copia de perfiles, mods, descargas y partidas. Cierra MO2 y los juegos. El instalador no tiene firma digital. Comprueba su huella con `SHA256SUMS.txt`, elige **Actualizar MO2 Revamped** y selecciona la carpeta actual. El instalador pide permisos de administrador. Después puedes abrir MO2 con permisos normales.

Para recuperar los archivos del programa, elige **Restaurar copia anterior** antes de la siguiente actualización. Conserva una copia aparte de tus datos.

[Guía de recuperación](user-guide/es/instalar-y-actualizar.md) · [Windows 2.0.0](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0) · [Linux 1.0.0 RC.1 en pruebas](https://github.com/ArialSenki/MO2-Revamped/releases/tag/linux-v1.0.0-rc.1)

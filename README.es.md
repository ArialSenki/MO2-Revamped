# MO2 Revamped

[English](README.md) · [Español](README.es.md)

Gestiona los mods de varios juegos desde una sola instalación. Prueba otro orden de carga en un perfil aparte, compara archivos en conflicto y abre el juego con los mods que elijas.

**[Windows x64 · 2.0.1 estable](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.1)** · **[Linux x86-64 · 1.0.0 RC.1 en pruebas](https://github.com/ArialSenki/MO2-Revamped/releases/tag/linux-v1.0.0-rc.1)** · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files) · [Guía de uso](docs/user-guide/es/README.md)

La candidata para Linux usa Steam nativo y Proton Experimental. Tiene su propio instalador y sus propias actualizaciones. En Nexus la encontrarás junto a la versión de Windows en **Main files**. [Instalación, actualización y restauración en Linux](https://github.com/ArialSenki/MO2-Revamped/blob/linux-v1.0.0-rc.1/docs/user-guide/es/linux-wine-proton.md)

## [Qué cambia en la 2.0.1 para Windows](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.1/docs/Windows-2.0.1.es.md)

Si usas la 2.0.0, te recomiendo actualizar. Haz una copia de tus perfiles, mods, descargas y partidas antes de empezar.

- El instalador comprueba los archivos que copia y el desinstalador que abre. Para migrar datos, concede los permisos con la misma cuenta de Windows.
- MO2 te pide permiso antes de ejecutar scripts FOMOD en C# dentro de una colección. También comprueba las rutas de extracción y las descargas, y mejora la lectura de textos de archivos ESP.
- Puedes recuperar categorías de Nexus a partir de las descargas y reanudar una colección al volver a incluir un mod omitido.
- Al copiar un perfil conservas los últimos ajustes. Al transferir una partida, se incluyen sus archivos asociados.

## Instalar o actualizar en Windows

Necesitas Windows 10 desde la versión 1809 o Windows 11, de 64 bits. La instalación completa necesita los dos paquetes de Visual C++ para [x64](https://aka.ms/vc14/vc_redist.x64.exe) y [x86](https://aka.ms/vc14/vc_redist.x86.exe). La edición aislada solo necesita el de x64. Consulta las [ediciones compatibles de cada juego](docs/user-guide/es/juegos.md).

1. Haz una copia de tus perfiles, mods, descargas y partidas. Cierra MO2. Si acabas de instalar el juego, ábrelo una vez desde su lanzador habitual.
2. En GitHub, descarga `MO2-Revamped-Setup-2.0.1.exe` y `SHA256SUMS.txt` en **Assets**. En Nexus, elige **Manual download** y extrae el ZIP.
3. Comprueba la huella SHA-256 y ejecuta el instalador. No tiene firma digital y pide permisos de administrador. Elige **Actualizar MO2 Revamped** y tu carpeta actual o **Instalar MO2 Revamped** si empiezas de cero.
4. Abre MO2 con permisos normales y elige o crea una instancia para el juego. Para las descargas de Nexus, ve a **Ajustes → Nexus → Introducir la clave de API manualmente**. Mantén tu clave en privado. Para recibir los enlaces, elige **Registrar MO2 para los enlaces de descarga de Nexus**. Sin Premium, confirma cada descarga en su página de Nexus.
5. Activa los mods, elige el juego o el lanzador que necesite y pulsa **Ejecutar**.

**Si vienes del Mod Organizer 2 original**, instala Revamped en otra carpeta. **Copiar datos** crea una copia portable. Revisa las carpetas compartidas antes de modificar archivos. Usa **Actualizar** solo con una instalación de Revamped.

Para volver atrás, abre el instalador y elige **Restaurar copia anterior** antes de la siguiente actualización. Esta opción recupera los archivos del programa. Conserva tus propias copias de mods, perfiles y partidas. [Instalación y recuperación](docs/user-guide/es/instalar-y-actualizar.md)

## Otras versiones

- [Windows 2.0.0](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0) · [RC.7 para Windows](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7) · [Historial de versiones](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.1/HISTORY.md).
- [Linux Dev Preview 1 de RC.6](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.6). Si usaste su instalador, haz una copia de tus datos y elige **Actualizar** en el instalador de la RC.1.

## Ayuda

[Solución de problemas](docs/user-guide/es/problemas.md) · [Comunicar un problema](https://github.com/ArialSenki/MO2-Revamped/issues/new/choose) · [Pruebas realizadas](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.1/docs/RELEASE-AUDIT.md)

Indica la versión de Revamped, el juego, la edición, el sistema operativo y los pasos para reproducir el problema. Revisa los informes antes de compartirlos. Omite las claves, las rutas personales, los enlaces privados y las partidas.

MO2 Revamped es una edición independiente de [Mod Organizer 2](https://github.com/ModOrganizer2/modorganizer) 2.5.2 mantenida por **ArialSenki**. [Créditos y licencia](README.md#credits-and-license)

# MO2 Revamped

**[Descargar la beta 21](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v1.1.0-beta.21)** · [Juegos](docs/user-guide/es/juegos.md) · [Guía completa](docs/user-guide/es/README.md) · [Historial](HISTORY.md) · [English](README.md)

Mantengo esta edición no oficial de [Mod Organizer 2](https://github.com/ModOrganizer2/modorganizer), basada en MO2 2.5.2. Puedes gestionar varios juegos desde una misma instalación. Crea una instancia por juego y usa perfiles para probar listas distintas. Por ejemplo, puedes tener dos perfiles de Skyrim y una instancia de Baldur’s Gate 3 con sus propios mods y descargas.

## Qué versión elegir

| Versión | Para qué sirve | Código |
| --- | --- | --- |
| [1.1.0 beta 21](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v1.1.0-beta.21) | Beta principal. También está en [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files). | [Beta 21](https://github.com/ArialSenki/MO2-Revamped/tree/v1.1.0-beta.21) |
| [2.0.0-dev.1](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-dev.1) | Versión experimental e inestable para probar en Windows. | [Desarrollo](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.0-dev.1) |
| [1.0.2](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v1.0.2) | Versión estable anterior. | [1.0.2](https://github.com/ArialSenki/MO2-Revamped/tree/v1.0.2) |

La rama `main` contiene el código de la beta 21. Para instalarla, abre **Assets** en su publicación y descarga `MO2-Revamped-Setup-1.1.0-beta.21.exe` y `SHA256SUMS.txt`. El botón **Code** descarga los archivos fuente.

Si vas a probar la 2.0, utiliza una carpeta independiente y un perfil nuevo. Haz las pruebas de actualización sobre una copia. Esta versión permite probar el despliegue directo en Cyberpunk 2077, los extensores de scripts por perfil y la comprobación de archivos de Steam.

## Compatibilidad por juego

La instalación estándar admite los juegos compatibles con MO2. Estas son algunas de las herramientas específicas de la beta 21.

- **[Skyrim, Fallout, Starfield y otros juegos de Bethesda](docs/user-guide/es/juegos.md#juegos-de-bethesda)**. Organiza los plugins y comprueba la versión del extensor de scripts.
- **[Baldur’s Gate 3](docs/user-guide/es/juegos.md#baldurs-gate-3)**. Ordena los paquetes por dependencias, revisa conflictos entre archivos PAK y consulta actualizaciones de mod.io.
- **[Cyberpunk 2077](docs/user-guide/es/juegos.md#cyberpunk-2077)**. Comprueba qué archivo tiene prioridad y gestiona los REDmods.
- **[The Witcher 3](docs/user-guide/es/juegos.md#the-witcher-3), [Stardew Valley](docs/user-guide/es/juegos.md#stardew-valley) y [Valheim](docs/user-guide/es/juegos.md#valheim)**. Consulta las herramientas, los requisitos y las rutas de cada juego.
- **[Elden Ring y Nightreign](docs/user-guide/es/juegos.md#elden-ring-y-nightreign)**. Ordena las DLL y separa las partidas por perfil para jugar sin conexión.

La opción de instalación aislada está destinada a Elden Ring y Nightreign. Para el resto, elige la instalación estándar y crea una [instancia](docs/user-guide/es/instancias.md).

## Primeros pasos

1. Guarda una copia de perfiles, partidas, mods y descargas. Abre el juego una vez desde su lanzador habitual.
2. En Windows 10 u 11 de 64 bits, comprueba la suma SHA-256 del instalador. El instalador no lleva firma digital. Elige una carpeta donde puedas escribir, fuera de Archivos de programa.
3. Crea la instancia. Para descargar desde Nexus en la beta 21, entra en **Ajustes → Nexus → Introducir la clave API manualmente**. Guarda la clave en privado.
4. Instala y activa los mods. Elige el juego o el lanzador que requiera y pulsa **Ejecutar** desde MO2.

Para actualizar, restaurar o desinstalar, consulta [Instalar y actualizar](docs/user-guide/es/instalar-y-actualizar.md). Restaurar el programa no deshace los cambios que hayan hecho los mods en tus partidas. Consulta también las [limitaciones de Wine y Proton](docs/user-guide/es/linux-wine-proton.md) y la guía de [colecciones y Wabbajack](docs/user-guide/es/colecciones-y-wabbajack.md).

## Si algo falla

Revisa los [problemas conocidos por versión](docs/KNOWN-ISSUES.md) y la [guía de diagnóstico](docs/user-guide/es/problemas.md). Para [abrir una incidencia](https://github.com/ArialSenki/MO2-Revamped/issues/new/choose), indica la versión de Revamped, el juego, la plataforma y cómo reproducir el fallo. Revisa los registros antes de compartirlos y elimina rutas personales, claves, enlaces privados y datos de cuenta.

[Compilación](docs/BUILDING.md) · [Créditos y licencia](README.md#credits-and-license) · [Avisos de terceros](THIRD-PARTY-NOTICES.md)

# MO2 Revamped 2.0.0 para Windows

[English](Windows-2.0.0.md) · [Descargar](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0) · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files)

Si gestionas varios juegos, ahora puedes registrar los enlaces de Nexus para cada uno sin perder la configuración de los demás. También puedes elegir qué acciones quieres tener a mano en la barra de herramientas.

## Cambios desde la RC.7

### Colecciones y descargas

- Al registrar enlaces de Nexus desde varias instancias, MO2 conserva la asociación y los argumentos de inicio de cada juego. Los enlaces de colecciones distinguen entre una revisión concreta y la más reciente. Si corriges el juego, MO2 vuelve a comprobar el enlace.
- Puedes pausar una colección u omitir un mod hasta que empiece a instalarse. Actualiza la lista para recuperar las miniaturas que falten o mostrar colecciones que estaban bloqueadas. Sin conexión, la ventana de colecciones omite las consultas de fichas y miniaturas.
- Al pausar una descarga, conservas lo descargado. Al cancelarla, MO2 elimina el archivo parcial aunque ocultes la fila enseguida. Si vuelves a descargar un archivo, la entrada original sigue visible mientras decides qué hacer. Los archivos con fecha y hora idénticas conservan su grupo al actualizar la lista.

### Instalación y organización de mods

- FOMOD reconoce las carpetas de los ZIP aunque sus nombres mezclen mayúsculas y minúsculas. El botón **Atrás** respeta los pasos ocultos y evita instalar archivos de opciones que no viste. Las vistas previas animadas también funcionan con la extensión `.GIF` en mayúsculas. Al cerrar el instalador, MO2 libera la memoria de las condiciones de cada página.
- En **Ajustes → Apariencia → Barra de herramientas y paneles**, activa **Todos los mods** para instalar mods, buscar actualizaciones o asignar categorías. Con **Añadir a la lista** puedes insertar un mod o separador en la fila elegida. Ordena por prioridad y selecciona un solo mod o separador. Ambos menús vienen ocultos.
- Si la lista cambia mientras eliges un archivo, nombre o color y MO2 pierde la referencia al destino, te pide que vuelvas a elegirlo. Si fusionas o sustituyes un mod en una instalación por lotes, el siguiente mod nuevo conserva la posición elegida.
- El doble clic abre el conflicto de la fila seleccionada. Los filtros guardados identifican las categorías por tipo e identificador aunque las reordenes o cambies de idioma.

### Windows e interfaz

- El instalador comprueba el destino antes de indicar que está listo, respeta tu elección para los enlaces de Nexus y muestra juntos los componentes de Visual C++ que faltan. Si Windows pide reiniciar, hazlo antes de abrir MO2.
- El instalador aclara cuándo hay una copia que restaurar y avisa si puedes perder cambios al forzar el cierre. Con un inventario válido, conserva tus archivos de tipos de PyQt. Si sustituye una biblioteca modificada, consulta la copia de restauración y las instrucciones de abajo.
- Los textos y las rutas largas se ajustan mejor en ventanas pequeñas. Al seleccionar un campo, el texto mantiene su alineación. Las marcas y los separadores de menú se ven mejor con distintas escalas. El instalador respeta la configuración de animaciones de Windows.
- Al cambiar la búsqueda en la guía, verás un tema que coincida con la nueva consulta. Los textos de búsqueda y varios menús en español son más claros. Revisa los informes de diagnóstico antes de compartirlos.

## Próximas actualizaciones

Publicaré parches centrados en la seguridad y detallaré cada corrección en el historial de cambios.

## Instalar, actualizar o volver atrás

1. Necesitas Windows 10 desde la versión 1809 o Windows 11, en x64. Guarda una copia de perfiles, mods, descargas, partidas y archivos personalizados. Cierra MO2.
2. En GitHub, descarga `MO2-Revamped-Setup-2.0.0.exe` y `SHA256SUMS.txt`. En Nexus, elige **Manual download** y extrae el ZIP. Comprueba la huella del EXE. El instalador no tiene firma digital y pide permisos de administrador.
3. Elige **Actualizar MO2 Revamped** y selecciona la carpeta actual. Si empiezas de cero, elige **Instalar MO2 Revamped**. Después puedes abrir MO2 con permisos normales.

El instalador conserva un solo punto de restauración automático. Antes de volver a actualizar, elige **Restaurar copia anterior** para recuperar los archivos del programa. Si un archivo está bloqueado, cierra la aplicación que lo usa y vuelve a intentarlo. Los mods, perfiles y partidas mantienen sus cambios.

Antes de reemplazar la copia o desinstalar conservando los datos, el instalador guarda los cambios que reconoce y no puede restaurar en su sitio en `%LOCALAPPDATA%\MO2 Revamped Installer\preserved-edits`. Los registros antiguos pueden omitir cambios. Conserva las copias marcadas para revisión manual hasta comprobar su contenido.

[Instalación y recuperación](user-guide/es/instalar-y-actualizar.md) · [Pruebas realizadas, en inglés](RELEASE-AUDIT.md) · [Versión anterior](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7) · [Comunicar un problema](https://github.com/ArialSenki/MO2-Revamped/issues/new/choose)

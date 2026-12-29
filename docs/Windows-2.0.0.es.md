# MO2 Revamped 2.0.0 para Windows

[English](Windows-2.0.0.md)

Ya puedes abrir dos instancias a la vez sin perder la configuración de los enlaces de Nexus. Los enlaces de colecciones llegan al gestor que elegiste para cada juego y se mantienen tus argumentos de inicio.

## Cambios desde RC.7

- Si pausas una colección u omites un mod justo antes de que empiece a instalarse, MO2 respeta tu elección. Actualiza la lista para volver a cargar las miniaturas que falten.
- FOMOD reconoce las carpetas de un ZIP aunque mezclen mayúsculas y minúsculas. Al cerrar el instalador, libera la memoria de las condiciones de cada página.
- Si cancelas una descarga y ocultas la fila enseguida, ya no queda un archivo a medias. Si la pausas, puedes reanudarla desde donde la dejaste.
- El instalador mantiene tu elección para los enlaces de Nexus al confirmar. Con un inventario válido, las actualizaciones respetan tus archivos de tipos de PyQt. Si hay que retirar una biblioteca incompatible que añadiste o editaste, búscala en la copia de restauración. Tras otra actualización o una desinstalación conservando los datos, búscala en la carpeta preserved-edits.
- Si la lista cambia mientras eliges un archivo, nombre o color y MO2 pierde la referencia a la fila original, te pide que vuelvas a elegir el destino. Al fusionar o sustituir un mod en una instalación por lotes, el siguiente mod nuevo conserva la posición que elegiste.
- Los enlaces de colecciones distinguen entre una revisión concreta y la última disponible. MO2 rechaza los números de revisión incorrectos. En modo sin conexión, la ventana de la colección omite las consultas de la ficha y su miniatura.
- En **Ajustes > Apariencia > Barra de herramientas y paneles**, activa **Todos los mods** para instalar mods, buscar actualizaciones o asignar categorías. Activa **Añadir a la lista** para insertar un mod o separador en la fila elegida. Ordena por prioridad y selecciona un solo mod o separador. Ambos menús vienen ocultos.
- Si corriges el juego en un enlace de colección de Nexus, la ventana vuelve a comprobarlo aunque la colección y la revisión sean las mismas.
- Si vuelves a descargar un archivo, la entrada original sigue visible aunque la lista se actualice mientras decides.
- Al actualizar la lista vuelven a aparecer las colecciones que estaban bloqueadas. Si dos archivos tienen la misma fecha y hora, las descargas ya no cambian de grupo al refrescar.
- Al cambiar de idioma en el instalador también cambian el botón de novedades y el nombre del selector de idioma que lee el lector de pantalla.

## Instalar o actualizar

Necesitas Windows 10 desde la versión 1809 o Windows 11, en x64. Comprueba la huella de `MO2-Revamped-Setup-2.0.0.exe` con `SHA256SUMS.txt`. El instalador no tiene firma digital y pide permisos de administrador. Después puedes abrir MO2 normalmente.

Haz una copia de tus perfiles, mods, descargas y partidas. Cierra MO2, elige **Actualizar MO2 Revamped** y selecciona su carpeta actual. Si empiezas de cero, elige **Instalar MO2 Revamped**. Para separar Elden Ring o Nightreign, crea una **copia aislada** desde el asistente de instancias de MO2.

Si quieres volver atrás, elige **Restaurar copia anterior** antes de actualizar otra vez. Si hay un archivo bloqueado, cierra el programa que lo usa y vuelve a intentarlo. Conserva las copias marcadas para revisión manual hasta comprobar tus cambios locales.

[Guía de instalación y recuperación en inglés](user-guide/installing-and-updating.md) · [Notas de RC.7 en inglés](GITHUB-RELEASE-2.0.0-rc.7.md)

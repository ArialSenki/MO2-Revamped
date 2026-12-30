# MO2 Revamped 2.0.2 para Windows x64

[English](Windows-2.0.2.md) · [Descargar](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.2) · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files)

Ya puedes usar las categorías de Nexus de tu juego sin conexión desde el primer inicio. Si juegas a Elden Ring o Nightreign con mods que usan DLL, revisa los nuevos permisos antes de abrir el juego.

## Categorías de Nexus

- **Instancias nuevas.** MO2 incluye [1.066 categorías en 67 catálogos de juegos](nexus-categories.md). Puedes consultarlas y asignarlas sin vincular una cuenta. Al conectarte, MO2 puede actualizar la lista del juego activo.
- **Instancias existentes.** Conservas las categorías personalizadas, las asignaciones y las categorías superiores. El editor reconoce los identificadores duplicados de listas antiguas. Si no puede guardar los dos archivos de categorías, mantiene los cambios pendientes para que puedas reintentarlo al desbloquearlos.
- **Mods sin categoría.** MO2 puede completar los huecos con los datos guardados de Nexus y respetar tus elecciones manuales. Por ejemplo, NGIO NG 2.4.0 Beta 8 para Skyrim SE pertenece a **Bug Fixes**. Si los datos solo están en la carpeta de descargas, prueba **Todos los mods > Asignar categorías automáticamente**. Esta acción puede sustituir tus elecciones manuales. Si el archivo carece de esos datos, elige la categoría a mano.

## Permisos e instalación de mods

- **Elden Ring y Nightreign.** La carga de DLL de mods viene desactivada. Para usarla, abre **Ajustes > Plugins** y activa `load_native_dlls` en el complemento del juego. Revisa cada archivo y vuelve a iniciar el juego desde MO2. Si cambia una DLL, MO2 te pedirá permiso otra vez. Desactivar la opción revoca los permisos anteriores.
- **Elden Ring Reforged.** MO2 comprueba Gideon junto con sus dependencias. Puede volver a preguntarte aunque ya hubieras autorizado el ejecutable. Si eliges **Ahora no**, el mod queda instalado. Puedes crear las imágenes más tarde desde **Herramientas > Imágenes de interfaz de Reforged**.
- **FOMOD y OMOD.** MO2 pide permiso cada vez que va a ejecutar un script FOMOD en C# y carga las imágenes del asistente a medida que las necesitas. Las vistas previas y ventanas de OMOD solo muestran imágenes locales de los datos extraídos del mod. Puedes elegir una opción aunque falte su imagen.
- **WinRAR.** Si falla el lector integrado, MO2 pide permiso para usar una instalación firmada de WinRAR 7.13 o posterior. La extracción externa se ejecuta con permisos restringidos y se detiene si Windows no puede aplicarlos. WinRAR es opcional y se instala por separado.

## Instalador, descargas y vistas previas

- **Instalador de Windows.** Comprueba sus componentes antes de ejecutarlos y pide autorización para migrar las carpetas externas que figuran en la configuración anterior.
- **Colecciones y Wabbajack.** MO2 comprueba el tamaño de las listas, el espacio disponible y los límites de extracción. Al calcular el espacio, tiene en cuenta las demás descargas activas. Wabbajack verifica cada destino HTTPS y cada redirección. Si un proxy impide comprobar el destino, usa la descarga manual.
- **Nexus, NXM y LOOT.** MO2 limita el formato de las descripciones, omite los detalles de los enlaces de descarga en los registros y conserva los gestores de enlaces NXM que falten temporalmente. LOOT muestra los mensajes como texto y solo abre enlaces web al pulsarlos.
- **Archivos grandes.** MO2 comprueba las texturas DDS antes de decodificarlas y lee por partes las cabeceras ESP, ESM y ESL para limitar el uso de memoria.

## Actualizar o volver atrás

Guarda una copia de perfiles, mods, descargas y partidas. Cierra MO2 y los juegos. El instalador no tiene firma digital. Comprueba su huella con `SHA256SUMS.txt`, elige **Actualizar MO2 Revamped** y selecciona la carpeta actual. El instalador pide permisos de administrador. Después puedes abrir MO2 con permisos normales.

Para recuperar los archivos del programa, elige **Restaurar copia anterior** antes de la siguiente actualización. Conserva una copia aparte de tus datos.

[Guía de recuperación](user-guide/es/instalar-y-actualizar.md) · [Windows 2.0.1](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.1) · [Linux 1.0.0 RC.1 en pruebas](https://github.com/ArialSenki/MO2-Revamped/releases/tag/linux-v1.0.0-rc.1)

# MO2 Revamped 2.0.0-rc.6 · Linux Dev Preview 1

**Versión experimental para pruebas.** Guarda una copia de perfiles, mods y partidas. Steam Deck y Gaming Mode siguen en evaluación. El acceso al menú conserva el nombre Linux RC.6 por compatibilidad.

Extrae el archivo tar.gz y haz doble clic en **Instalar MO2 Revamped**. Pulsa **Instalar**. Si Steam solicita descargar Proton Experimental, acepta en Steam y deja que el asistente continúe. Al terminar, abre **MO2 Revamped (Linux RC.6)** en el menú de aplicaciones. No necesita sudo.

En Thunar el archivo extraído conserva el permiso de ejecución. Si el navegador o el gestor de archivos lo quita, abre Propiedades → Permisos y permite ejecutar el archivo como programa. Una unidad montada con noexec requiere extraerlo en otra ubicación.

Requiere Linux x86-64, Python 3 con /usr/bin/python3 y Steam nativo iniciado al menos una vez. Cierra los juegos. El doble clic requiere Zenity. La versión de consola se conserva para equipos que no lo tengan. Si falta Proton Experimental, Steam solicitará confirmar su descarga. El instalador espera hasta 20 minutos y se puede repetir. Usa el nombre «MO2 Revamped (Linux RC.6)» en el menú de aplicaciones. El acceso ejecuta Proton directamente.

## Alcance

- El destino es $XDG_DATA_HOME/mo2-revamped/linux-rc6, normalmente ~/.local/share/mo2-revamped/linux-rc6. Es independiente del anterior directorio rc6. No importa perfiles o claves.
- Los prefijos del juego se crean solo cuando no existe el directorio correspondiente. Se conservan incluso los incompletos o de otra versión. En estos casos se indica la incidencia al finalizar. Para cada juego ya instalado se usa el Proton de Steam con getcompatpath, sin ejecutar el juego. No se altera la selección de compatibilidad de Steam. El primer inicio normal del juego puede seguir siendo necesario para sus ajustes INI, bibliotecas y partidas. Selecciona la instancia en el asistente de MO2. El instalador no asocia nxm por encima de otra aplicación.
- La primera instalación prepara los prefijos y el acceso al menú. El mantenimiento conserva los accesos, las asociaciones y los prefijos existentes.
- El modo gráfico requiere Zenity. Para usar la consola, ejecuta el instalador con --check para diagnosticar, --only-mo2 para omitir los juegos en la instalación inicial, --update para actualizar o --rollback para intercambiar la versión actual y la anterior. --yes omite la confirmación.

## Actualización y reversión

1. Cierra MO2, los juegos y los gestores de enlaces de esta instalación. Deja las aplicaciones cerradas hasta que termine el mantenimiento.
2. Extrae el paquete nuevo y abre **Instalar MO2 Revamped**. Selecciona **Actualizar**. Usa siempre paquetes de confianza.
3. Tras actualizar, abre de nuevo el instalador y elige **Volver a la versión anterior** si lo necesitas. Puedes regresar a la nueva con **Actualizar**. Cada operación muestra las primeras doce cifras de la huella SHA-256 del ejecutable activo y el anterior para distinguir compilaciones de RC.6.

El asistente reconoce las entregas Linux-Doble-Clic, RC6-1280x800 y RC6-Gamescope si están en el destino anterior y los archivos originales coinciden. No adopta instalaciones manuales ni otras rutas. En la primera actualización comprueba todos los archivos originales. Después comprueba los que se van a reemplazar. Si detecta un conflicto, conserva el archivo y se detiene. No elimines tu instalación para resolver un conflicto.

Solo se actualizan los archivos gestionados que cambian. Las carpetas de perfiles, mods, descargas, partidas y Overwrite quedan al margen. Los cambios hechos en los perfiles y mods después de actualizar se mantienen también al volver atrás. La reversión del programa no sustituye una copia de seguridad de datos personales ni deshace migraciones realizadas por un complemento al ejecutarse.

En el directorio linux-rc6, versions.json registra la versión activa y una anterior. La carpeta versions guarda por huella el contenido necesario para el intercambio y puede acumular archivos de compilaciones anteriores. Conserva ambos. Si se interrumpe el proceso, vuelve a ejecutar el instalador antes de abrir MO2. Recuperará primero la versión coherente y a continuación realizará la operación elegida. No se requiere red para actualizar o revertir.

## Construcción

Compila desktop.c con cc -O2 -s -no-pie -Wl,-z,relro,-z,now desktop.c -o stub. Ejecuta python3 package.py SETUP MANIFIESTO ICONO SALIDA stub seguido de las rutas a los instaladores Linux anteriores que se deban reconocer. Junto al manifiesto debe estar Mo2RevampedSetup.payload.zip, idéntico al recurso incluido en el instalador. Solo se incluyen los manifiestos heredados. Ejecuta python3 -B test_install.py para comprobar el mantenimiento.

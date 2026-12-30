# MO2 Revamped 1.0.0-rc.1 para Linux

[Read in English](../linux-wine-proton.md) · [Guía de usuario](README.md)

La edición de Linux tiene instalador y actualizaciones propios. El programa
se basa en **Revamped 2.0.0 para Windows** y se ejecuta con Proton Experimental.
Por eso puedes ver las dos versiones en **Acerca de**.

## Instalar y abrir MO2

Necesitas Linux x86-64 con glibc 2.34 o posterior, Steam nativo, Python 3.9 o posterior en
`/usr/bin/python3` y al menos 2 GiB libres en el destino. Reserva espacio
aparte para Proton, los juegos y los mods. Para el asistente gráfico instala
GTK 4.6 o posterior con PyGObject, o usa los diálogos de Zenity.

1. Abre Steam e inicia sesión. Si acabas de instalar el juego, ábrelo una
   vez desde Steam para crear sus ajustes. Cierra el juego y MO2. Guarda
   una copia de perfiles, mods, descargas y partidas.
2. Comprueba la huella SHA-256 del archivo `.tar.gz` de Linux y extráelo.
   Haz doble clic en **Instalar MO2 Revamped** con tu cuenta habitual, sin
   `sudo`. Si falta el permiso de ejecución, actívalo en las propiedades del
   archivo. Elige una carpeta donde se puedan ejecutar programas.
3. Revisa el destino y pulsa **Instalar**. Si falta Proton Experimental,
   confirma la descarga en Steam. El asistente espera hasta 20 minutos.
   Si se agota el tiempo, vuelve a abrirlo cuando Steam termine.
4. Abre **MO2 Revamped (Linux)** desde el menú de aplicaciones. Crea una
   [instancia](instancias.md) para el juego, elige el perfil y usa
   **Ejecutar** en MO2 para jugar con los mods activos.

Un **prefijo** es la carpeta donde Proton guarda el entorno de Windows de
cada programa. MO2 tiene el suyo. En una instalación nueva, **Preparar los
juegos de Steam** crea únicamente los prefijos que falten para Skyrim Special
Edition y Fallout New Vegas si están instalados. Conserva los que ya existen.
Si MO2 indica que las versiones difieren, revisa la compatibilidad del juego
en Steam y ábrelo con Proton Experimental antes de volver a probar.

## Pantalla y Nexus

MO2 incluye Inter para el texto de la interfaz. Puedes cambiar el tamaño en
[Ajustes → Apariencia → Pantalla](ajustes.md#pantalla) y reiniciar MO2.
En paneles estrechos, desplaza la lista de plugins horizontalmente para ver
las demás columnas.

Para recibir enlaces `nxm://`, instala `xdg-mime` y abre la instancia de cada
juego. En [Ajustes → Nexus](ajustes.md#nexus), introduce tu clave de API y
elige **Registrar MO2 para los enlaces de descarga de Nexus**. El registro
manual puede cambiar el gestor predeterminado. Si cambias de instancia o
mueves el juego, vuelve a registrar los enlaces desde la instancia correcta.

Bajo Wine, el navegador integrado de MO2 desactiva el aislamiento de Chromium
por defecto. Usa tu navegador de escritorio para entrar en Nexus y mantén
en privado tu clave de API.

## Actualizar y volver atrás

Las instalaciones nuevas van en `$XDG_DATA_HOME/mo2-revamped/linux`, normalmente
`~/.local/share/mo2-revamped/linux`. Si ese destino aún no existe, el instalador
reconoce la copia gestionada de RC.6 en `mo2-revamped/linux-rc6` y la actualiza
en su sitio. La copia de pruebas `mo2-revamped/rc6` y las instalaciones manuales
quedan aparte. El instalador no importa perfiles ni credenciales de otras copias.

Los avisos de Linux enlazan al paquete de Linux en GitHub. Cierra MO2, los
juegos y las herramientas, extrae el paquete nuevo y abre **Instalar MO2
Revamped → Actualizar**. Si se interrumpe, vuelve a abrir el instalador antes
de iniciar MO2. Si hay un conflicto local, conserva el archivo indicado y
revisa qué ha cambiado.

**Volver a la versión anterior** recupera los archivos del programa guardados
al actualizar. Tus mods, perfiles, descargas y partidas conservan los cambios
posteriores. Mantén `versions.json` y la carpeta `versions` junto al prefijo.

## Comprobar la instalación

Desde la carpeta extraída puedes ejecutar estas comprobaciones en la terminal.

```bash
./"Instalar MO2 Revamped" --check
./"Instalar MO2 Revamped" --verify
```

La primera detecta Steam, Proton y los juegos. La segunda compara los archivos
del programa con el registro de la instalación activa. Sin entorno gráfico,
ejecuta el mismo archivo sin opciones para instalar. Usa `--only-mo2` para
omitir los prefijos de juegos, `--update` para actualizar o `--rollback` para
volver atrás. `--lang es` y `--lang en` eligen idioma. `--yes` omite los diálogos.

Si MO2 no arranca, comprueba que la biblioteca de Steam esté montada y Proton
haya terminado de actualizarse. En el destino de instalación, revisa
`install.log` y `pfx/drive_c/MO2 Revamped/logs/startup_diagnostics.log`. Quita
rutas personales, claves y enlaces privados antes de [informar del problema](problemas.md).

## Alcance de las pruebas

Las pruebas en Linux cubrieron instalación y recuperación, instancias de
Skyrim SE y New Vegas, archivos visibles al activar mods y enlaces de Nexus
simulados. Quedan pendientes la descarga con una cuenta real de Nexus en esta
versión, guardar y cargar partidas, Steam Flatpak y una Steam Deck física
en modo Juego.

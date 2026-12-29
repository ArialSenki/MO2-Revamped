# Solución de problemas e informes de errores

## Dónde mirar primero

- **La campana de notificaciones** de la barra de comandos lista los problemas
  que han encontrado los plugins, como un extensor de scripts que falta o un mod
  que necesita otro. Un punto en la campana indica que hay algo que leer;
  **Arreglarlo** soluciona un problema cuando puede.
- **El panel de registro:** **…** > **Panel de registro** muestra el registro de
  MO2 en la parte de abajo de la ventana.
- **La sección del juego** en [Juegos](juegos.md) lista sus problemas
  habituales.

## Problemas habituales

**El juego arranca sin mods.** Inícialo desde MO2 (**Ejecutar**), no desde
Steam, GOG ni su lanzador. Si es un programa que añadiste tú, revísalo en
**Ejecutables**.

**Un mod parece no hacer nada.** Puede que otro mod más abajo en la lista gane
el conflicto: el resumen **Con conflictos** y los colores de conflicto del mod lo
muestran. En los juegos con plugins, comprueba que su plugin está marcado en la
pestaña **Plugins**.

**Faltan archivos que crea el juego o una herramienta.** Van a **Overwrite**;
el resumen **Overwrite** lo abre. Muévelos a un mod para tenerlos aparte.

**Las descargas de Nexus no llegan a MO2.** Abre la instancia que quieras usar,
conecta tu cuenta en **Ajustes → Nexus** y elige **Registrar MO2 para los enlaces
de descarga de Nexus**. En [Linux](linux-wine-proton.md#pantalla-y-nexus),
registra la instancia de cada juego con el mismo gestor de enlaces.

**Nexus dice que se ha llegado al límite de solicitudes.** MO2 espera a que el
límite se reinicie; las colecciones y las listas siguen donde se quedaron.

**MO2 no se abre.** En Windows, abrir una segunda copia trae al frente la ventana
que ya está abierta. Cierra primero esa copia, aunque sea el Mod Organizer 2
original. En Linux, [comprueba la instalación y Proton](linux-wine-proton.md#comprobar-la-instalación).

**Un plugin cierra MO2 al arrancar.** El siguiente inicio ofrece saltarlo o
ponerlo en la lista negra. Ajustes > Plugins > **Lista negra de plugins** lista
los que están en ella.

**La ventana se ve mal después de cambiar de monitor.** Ajustes > Soluciones >
**Restablecer la geometría de las ventanas**.

## Después de un cierre inesperado

Cuando MO2 se cierra de golpe, guarda un volcado de error. En el siguiente
inicio, un aviso lo dice, con estos botones:

- **Crear informe de errores** prepara el informe que se explica abajo;
- **Abrir la carpeta** abre la carpeta de volcados;
- **Cerrar**.

Los volcados están en la carpeta `crashDumps` de la instancia, como
`ModOrganizer-<versión>-<fecha>.dmp`. Ajustes > Diagnóstico fija cuánto detalle
tienen y cuántos se guardan.

## Crear un informe de errores

Pulsa **Ctrl+H** para abrir el menú **…** y elige **Crear informe de errores**.
Si no aparece, activa **MO2 Revamped Information** en **Ajustes → Plugins** y
reinicia MO2. El informe aún puede contener datos personales. Revisa la vista
previa antes de compartirlo.

La vista previa, **Esto es exactamente lo que compartirá el informe**, lista
cada archivo y muestra su contenido. **Guardar ZIP…** lo guarda y **Copiar
resumen** copia el texto principal.

**Qué contiene**

- `report.txt`: la versión y el canal de MO2 Revamped, Qt, Python y el sistema,
  el juego y su versión, la instancia, el perfil con sus mods, los plugins y los
  volcados de error encontrados (solo sus nombres).
- El final del registro de MO2, de los registros más nuevos del sistema de
  archivos virtual y de los diagnósticos de memoria.
- En Elden Ring y Nightreign, los registros del puente y el estado de las
  herramientas.
- `included-files.txt`, la lista de archivos.

**Lo que nunca contiene:** mods, descargas, partidas ni los propios volcados de
error.

**Qué intenta ocultar el informe**

| Dato privado | Se cambia por |
| --- | --- |
| Tu nombre de usuario de Windows, también en forma corta y de URL | `%USERNAME%` o `\Users\<user>` |
| El nombre de tu PC y su dominio | `<pc>` |
| Direcciones de correo | `<email>` |
| Claves API, tokens, contraseñas, cookies y claves de Nexus | `<removed>` |
| IDs de cuenta de Steam | `<steamid>` |

## Informar de un problema

Abre una [incidencia en GitHub](https://github.com/ArialSenki/MO2-Revamped/issues/new/choose).
Indica la versión de Revamped, el tipo de instalación, el juego, su versión
y edición. Añade tu versión de Windows o tu distribución de Linux y la versión
de Proton. Describe los pasos, qué esperabas y qué ocurrió.

Revisa la vista previa y cada archivo antes de compartirlo. Retira las
rutas personales, los datos de cuenta, las claves y los enlaces privados.
Si tienes dudas, comparte solo un resumen. Evita adjuntar partidas y
volcados de memoria, que pueden contener datos personales.

## Registros y archivos

| Qué | Dónde |
| --- | --- |
| Registro de MO2 | `<instancia>\logs\mo_interface.log` (se sustituye en cada inicio) |
| Registros del sistema de archivos virtual | `<instancia>\logs\usvfs-*.log` (se guardan los cinco últimos) |
| Volcados de error | `<instancia>\crashDumps` |
| Diagnósticos de inicio y de memoria | `<carpeta de MO2>\logs`, o `%TEMP%` |
| Ajustes de la instancia | `<instancia>\ModOrganizer.ini` |
| Ajustes del propio MO2 | `%LOCALAPPDATA%\MO2 Revamped\MO2-Revamped-Global.ini` |
| Registros del instalador de Windows | `%ProgramFiles%\MO2 Revamped Setup\Installer Logs`, o `%TEMP%\MO2 Revamped\Installer Logs` |

En [Linux](linux-wine-proton.md#comprobar-la-instalación), el instalador guarda
`install.log` en la carpeta de instalación. Con Proton, los diagnósticos de
inicio están activos por defecto. En Windows, define `MO2_REVAMPED_DIAGNOSTICS=1`
antes de abrir MO2 para activarlos. Consulta [DIAGNOSTICS.md](../../DIAGNOSTICS.md)
(en inglés) para más detalles.

# Instalar y actualizar MO2 Revamped en Windows

[Read in English](../installing-and-updating.md) · [Guía de instancias](instancias.md) · [Instalador de Linux](linux-wine-proton.md)

Necesitas **Windows 10 (desde la versión 1809) o Windows 11**, en x64.
El instalador pide permisos de administrador. Después puedes abrir MO2 con tu
cuenta habitual.

## Antes de empezar

1. Descarga el instalador desde [GitHub](https://github.com/ArialSenki/MO2-Revamped/releases)
   o [Nexus Mods](https://www.nexusmods.com/site/mods/2612). Si recibes un ZIP,
   extráelo antes de ejecutar el instalador.
2. El instalador de la versión 2.0.0 no tiene firma digital. Compara la huella
   SHA-256 de `MO2-Revamped-Setup-2.0.0.exe` con la del mismo archivo en
   `SHA256SUMS.txt` de esa versión. Si no coinciden, no lo ejecutes.
3. Guarda una copia independiente de tus perfiles, mods, descargas, partidas
   y archivos personalizados. Cierra MO2, los juegos y las herramientas que
   estén usando sus archivos.

Elige uno de los **18 idiomas** en la esquina superior derecha del instalador.
La primera vez que abras MO2, usará ese idioma si aún no tienes uno guardado.
Si actualizas, MO2 conserva el idioma que ya usabas.

## Qué puede hacer el instalador

Vuelve a abrir el mismo instalador cuando necesites cambiar la instalación.

| Opción | Cuándo usarla |
| --- | --- |
| **Instalar MO2 Revamped** | Para empezar de cero. La carpeta predeterminada es `C:\MO2 Revamped`. |
| **Actualizar MO2 Revamped** | Para instalar esta versión sobre una copia de Revamped que ya tienes. |
| **Copiar datos** | Para crear una instalación portable nueva a partir de los datos de otro MO2. |
| **Restaurar copia anterior** | Para volver a la versión que guardó la última actualización. |
| **Desinstalar MO2 Revamped** | Para retirar una instalación y decidir qué datos conservar. |

### Dónde instalarlo

Elige una carpeta donde puedas escribir. Evita la raíz de la unidad y
`Archivos de programa`, donde los permisos de Windows pueden impedir que
MO2 guarde los cambios. Espera a que termine la comprobación de la carpeta
y revisa el destino antes de confirmar.

### Elden Ring y Nightreign

Para separar uno de estos juegos, instala MO2 y abre **Gestionar instancias…**.
Crea una instancia, elige **Copia aislada** y selecciona el juego y su carpeta
de instalación. Los perfiles, mods, descargas y ajustes de la
[copia aislada](instancias.md#instancias-aisladas) quedan en su propia carpeta.

Si ya tienes una instalación aislada de Elden Ring, incluso de la versión
1.0.1, usa **Actualizar MO2 Revamped** y selecciona la carpeta de esa copia.
Para instalar la edición aislada mediante un script, usa `/S /isolated` y
especifica una carpeta dedicada con `/dir`.

### Opciones al terminar

- **Abrir MO2 al terminar** y **Acceso en menú Inicio** vienen activados.
  **Acceso en escritorio** y **Cerrar el instalador al terminar** vienen
  desactivados.
- **Abrir los enlaces de Nexus (nxm://) con este MO2** dirige a esta instalación
  los botones **Mod manager download** de Nexus. Si ya los recibe otro gestor,
  el instalador indica cuál y deja la casilla sin marcar. También puedes
  registrar MO2 más tarde en [Ajustes → Nexus](ajustes.md#nexus).
- Si el instalador detecta archivos en uso, cierra las aplicaciones indicadas
  y vuelve a intentarlo. **Forzar el cierre de MO2** puede hacer que pierdas
  cambios sin guardar.

### Dependencias de Visual C++

La edición completa necesita los redistribuibles de Microsoft Visual C++
**x64 y x86**, versión **14.44 o posterior**, incluso en Windows de 64 bits.
La edición aislada de Elden Ring y Nightreign solo necesita **x64**.

Si falta una dependencia o es demasiado antigua, el instalador intenta
descargar y ejecutar el redistribuible firmado de Microsoft. Si no puede
completar la instalación, sigue las indicaciones del resumen e instala la
versión que falte ([x64](https://aka.ms/vc14/vc_redist.x64.exe) o
[x86](https://aka.ms/vc14/vc_redist.x86.exe)). Vuelve a ejecutar el instalador
de MO2. Si Windows pide reiniciar, hazlo antes de abrir el gestor.

## Actualizar

Elige **Actualizar MO2 Revamped** y selecciona la carpeta donde está
`ModOrganizer.exe`. Comprueba que sea la instalación que quieres actualizar.

El instalador guarda los archivos que va a sustituir. Conserva los perfiles,
mods, descargas y accesos directos. Marca las casillas de los accesos que te
falten. Si el paquete incluye un archivo en la misma ruta que uno que añadiste
o modificaste, como un plugin externo, puede sustituirlo. Cuando el instalador
detecta un cambio de este tipo, el resumen muestra un aviso y la ubicación de
la copia.

El instalador puede mover bibliotecas antiguas de PyQt u OMOD a la copia
aunque el paquete nuevo no incluya un archivo en esa ruta. Revisa el resumen.

### Copias de seguridad y cambios locales

La carpeta de copias es `%LOCALAPPDATA%\MO2 Revamped Installer\backups`.
**Solo puedes restaurar automáticamente la última actualización.** La siguiente
actualización sustituye esa copia y una desinstalación que conserva los datos
también la retira.

Antes de retirar la copia, el instalador guarda los cambios que reconoce y
que no puede devolver a su ubicación original. Los encontrarás en
`%LOCALAPPDATA%\MO2 Revamped Installer\preserved-edits`, en una carpeta por
instalación. Solo guarda una copia por ruta. Si ya hay otra versión distinta,
la operación se detiene. Mueve el archivo que indica el aviso a un lugar
seguro y vuelve a intentarlo.

Los registros de instalaciones antiguas pueden carecer de la información
necesaria para reconocer tus cambios. Si falta el inventario o no se puede
leer, el instalador conserva en `backups` las copias que no puede identificar.
Si los archivos instalados difieren de los nuevos, el resumen señala la copia
que debes revisar.

Una copia marcada para revisión manual puede contener personalizaciones y
archivos originales de otra versión, y ocupar varios cientos de MB. Se conserva
al actualizar de nuevo, restaurar o desinstalar manteniendo tus datos. Antes de
borrarla, guarda aparte lo que quieras recuperar y comprueba que ya no es la
copia activa de restauración.

## Restaurar la versión anterior

Abre el instalador y elige **Restaurar copia anterior** antes de volver a
actualizar. Selecciona la misma carpeta que actualizaste. Esta opción solo
está disponible en la ventana del instalador.

La restauración recupera los archivos del programa guardados al actualizar.
Mantiene tus perfiles, mods, descargas y los archivos que hayas modificado
desde entonces. Para recuperar una partida o un perfil anterior necesitas
tu propia copia de seguridad.

Si un archivo está en uso, cierra el programa que lo utiliza y repite
**Restaurar copia anterior** antes de actualizar o desinstalar. Hasta que
termine, la carpeta puede contener archivos de dos versiones.

## Copiar datos

**Copiar datos** crea una instalación portable nueva en
`C:\MO2 Revamped\Portable` o en la carpeta que elijas. Selecciona la
instalación de origen y su carpeta de datos. Puedes copiar perfiles y partidas,
mods instalados, descargas, Overwrite, preferencias de MO2, categorías y
el mapa de Nexus. La operación deja el origen intacto.

Si copias las preferencias y dejas sin marcar **Mods instalados** o
**Descargas**, la nueva instalación puede seguir usando las carpetas
originales. Lo mismo ocurre si esas carpetas son enlaces a otras ubicaciones.
Revisa las rutas del resumen antes de modificar archivos. Los cambios en una
carpeta compartida afectan a ambas instalaciones.

## Desinstalar

Elige **Desinstalar MO2 Revamped** y comprueba la ruta. De forma
predeterminada se quitan el programa, sus accesos directos y los archivos
temporales que creó al ejecutarse. Se conservan tus datos.

| Tipo de instalación | Para conservar tus datos | Si decides borrarlos |
| --- | --- | --- |
| Estándar | Deja sin marcar **Quitar también mis instancias, mods, descargas y ajustes**. | Esa casilla elimina los datos globales de `%LOCALAPPDATA%\MO2 Revamped` y las carpetas de instancias de MO2 dentro de la instalación. Solo se habilita si no queda otra instalación estándar registrada y el instalador se ejecuta con tu cuenta. |
| Portable o aislada | Elige **Conservar mis mods y datos**. | **Quitar todo…** elimina los datos de la copia y el respaldo de la actualización. Si la carpeta estaba vacía cuando instalaste MO2, también puede eliminar archivos ajenos que añadiste después. |

**Al borrar un perfil también se borran las partidas guardadas en él.**
El instalador conserva las carpetas de partidas compartidas de Elden Ring
y Nightreign y sus copias de seguridad. Antes de confirmar el borrado, guarda
aparte cualquier archivo que quieras conservar.

El instalador retira la asociación de enlaces de Nexus de la copia que quitas.
Si aún tienes otro gestor instalado, comprueba en **Ajustes → Nexus** cuál
quieres usar. Revisa el resumen para saber qué archivos se han conservado.
Si el instalador te ofrece quitar también archivos modificados, comprueba
antes si contienen cambios que quieras guardar.

Si aceptas retirar archivos de programa modificados, el instalador guarda
primero una copia en una carpeta con fecha dentro de
`%LOCALAPPDATA%\MO2 Revamped Installer\removed-files`. Los cambios que
sustituyó una actualización se guardan por separado en `preserved-edits`
en las condiciones indicadas más arriba.

## Instalación silenciosa

Sustituye `<versión>` por el número de la descarga. Los corchetes indican
opciones y no forman parte del comando.

```text
MO2-Revamped-Setup-<versión>.exe /S /dir="C:\MO2 Revamped" [/isolated] [/nodesktop] [/nostartmenu] [/nonxm] [/launch] [/forceclose]
MO2-Revamped-Setup-<versión>.exe /S /uninstall /dir="C:\MO2 Revamped" [/keepdata | /removeall [/removeappdata]] [/forceclose]
```

- `/S` admite los alias `/quiet`, `/silent` y `/verysilent`. `/D=` equivale a
  `/dir=`.
- Si la carpeta contiene una instalación de Revamped, el instalador la
  actualiza. Rechaza instalar una versión más antigua sobre una más reciente.
- `/keepdata` es la opción predeterminada al desinstalar. En una instalación
  estándar, `/removeall` exige también `/removeappdata`. En una copia portable
  o aislada, `/removeappdata` no es válido.
- `unins000.exe /S` desinstala la copia en cuya carpeta se encuentra.
- Para restaurar, abre la ventana del instalador. El modo silencioso rechaza
  `/restore`.

| Código de salida | Resultado |
| --- | --- |
| `0` | Operación completada. |
| `1` | Error. Consulta el registro. |
| `2` | Argumentos incorrectos. No se modificó la instalación. |
| `3` | Se instalaron los archivos, pero falta al menos un redistribuible de Visual C++. Instálalo y vuelve a ejecutar el instalador antes de abrir MO2. |

Los diez últimos registros se guardan en
`%ProgramFiles%\MO2 Revamped Setup\Installer Logs` o, si el instalador se
ejecuta sin permisos de administrador, en `%TEMP%\MO2 Revamped\Installer Logs`.

## El aviso de versión nueva

MO2 Revamped consulta GitHub como máximo una vez al día. Cuando encuentra una
versión nueva, muestra sus notas y te ofrece estas opciones.

- **Abrir en GitHub** y **Abrir en Nexus** abren la página de descarga. Para
  actualizar, descarga y ejecuta el instalador.
- **Recordármelo más tarde** vuelve a avisar en otro inicio.
- **Omitir esta versión** deja el aviso solo en la barra de estado.

En **Ajustes → General → Actualizaciones**, puedes activar o desactivar
**Avisarme cuando salga una nueva versión de MO2 Revamped**. Viene activado
de forma predeterminada. En **Versiones de las que avisar** puedes elegir
**Versiones estables**, **Estables y beta** o **Estables, beta y de desarrollo**.
Si no cambias esta opción, la versión estable solo te avisa de otras estables
y la beta incluye también las betas.

Si activas el modo sin conexión en **Ajustes → Soluciones**, MO2 omite la consulta.

## MO2 Revamped y el MO2 original

Puedes tener ambos instalados. Revamped guarda sus instancias globales en
`%LOCALAPPDATA%\MO2 Revamped\Instances`, separadas de las del MO2 original.
Usa **Copiar datos** si quieres traer una configuración existente.

De forma predeterminada, si vuelves a abrir MO2 se muestra la ventana que ya
estaba abierta. Si quieres cambiar entre el original y Revamped, cierra
primero el que estés usando.

"""Optional GTK 4 installer. Only the worker calls the installation backend."""
import os
import threading


def spanish():
    for key in ("LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"):
        name = os.environ.get(key)
        if name:
            return name.split(":")[0].split(".")[0].replace("-", "_").split("_")[0].lower() == "es"
    return False


def available():
    global Gtk, Gdk, GLib, Pango
    if not (os.getenv("DISPLAY") or os.getenv("WAYLAND_DISPLAY")):
        return False
    try:
        import gi
        gi.require_version("Gtk", "4.0")
        from gi.repository import Gtk, Gdk, GLib, Pango
        return (Gtk.check_version(4, 6, 0) is None and Gtk.init_check()
                and Gdk.Display.get_default() is not None)
    except (ImportError, ValueError, OSError):
        return False


# MO2's Fluent palettes. Keep the desktop's font family and text scaling.
DARK = ("#202226", "#2B2B2B", "#414348", "#FFFFFF", "#C5C5C5", "#4CC2FF", "#10222B")
LIGHT = ("#F3F3F3", "#FBFBFB", "#DCDCDC", "#1A1A1A", "#5D5D5D", "#005FB8", "#FFFFFF")


def _style(dark):
    bg, surface, line, text, muted, accent, ink = DARK if dark else LIGHT
    return f"""
    window.mo2, .mo2 headerbar {{
        background: {bg}; color: {text}; box-shadow: none; text-shadow: none;
    }}
    .mo2 headerbar {{ padding: 3px 12px; border-bottom: 1px solid {line}; }}
    .mo2 .body {{ padding: 20px 24px; background: {bg}; }}
    .mo2 .heading {{ font-size: 1.55em; font-weight: 650; }}
    .mo2 .strong {{ font-weight: 600; }}
    .mo2 .secondary {{ color: {muted}; font-size: 0.96em; }}
    .mo2 .group {{
        background: {surface}; color: {text}; border: 1px solid {line};
        border-radius: 9px; margin-top: 12px;
    }}
    .mo2 .entry {{ padding: 13px 16px; }}
    .mo2 .entry + .entry {{ border-top: 1px solid {line}; }}
    .mo2 .glyph {{ color: {accent}; }}
    .mo2 .footer {{ padding: 14px 24px; border-top: 1px solid {line}; }}
    .mo2 button {{
        background: transparent; color: {text}; border: 1px solid transparent;
        box-shadow: none; text-shadow: none; border-radius: 6px;
    }}
    .mo2 .footer button {{
        background: {surface}; border-color: {line}; padding: 8px 18px; min-width: 76px;
    }}
    .mo2 .footer .primary, .mo2 check:checked {{
        background: {accent}; color: {ink}; border-color: {accent}; font-weight: 600;
    }}
    .mo2 .footer .primary {{ min-width: 104px; }}
    .mo2 button:hover {{ box-shadow: inset 0 0 0 50px alpha({text}, 0.09); }}
    .mo2 button:active {{ box-shadow: inset 0 0 0 50px alpha({ink}, 0.16); }}
    .mo2 button:focus-visible, .mo2 checkbutton:focus-visible {{ outline: 2px solid {accent}; }}
    .mo2 check, .mo2 radio {{ background: {bg}; border-color: {muted}; }}
    .mo2 radio:checked {{ background: {accent}; border-color: {accent}; color: {ink}; }}
    .mo2.compact headerbar {{ padding: 0 8px; }}
    .mo2.compact .body {{ padding: 6px 16px; }}
    .mo2.compact .heading {{ font-size: 1.25em; }}
    .mo2.compact .group {{ margin-top: 0; }}
    .mo2.compact .entry {{ padding: 5px 12px; }}
    .mo2.compact .footer {{ padding: 6px 16px; }}
    .mo2.compact .footer button {{ padding: 5px 14px; }}
    .mo2 progressbar text {{ color: {text}; }}
    .mo2 progressbar trough {{ border: 0; background: {line}; min-height: 5px; }}
    .mo2 progressbar progress {{
        border: 0; margin: 0; min-width: 1px; min-height: 5px; background: {accent};
    }}
    """


def _label(text, style=None, *, selectable=False):
    label = Gtk.Label(label=text, xalign=0, wrap=True, selectable=selectable)
    label.set_wrap_mode(Pango.WrapMode.WORD_CHAR)
    if style:
        label.add_css_class(style)
    return label


def _column(spacing=0):
    return Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=spacing)


def _row(group, icon, title, detail, control=None, *, selectable=False):
    row = Gtk.Box(spacing=14)
    row.add_css_class("entry")
    image = Gtk.Image(icon_name=icon + "-symbolic", pixel_size=20)
    image.add_css_class("glyph")
    row.append(image)
    labels = _column(3)
    labels.set_hexpand(True)
    labels.append(_label(title, "strong"))
    labels.append(_label(detail, "secondary", selectable=selectable))
    row.append(labels)
    if control:
        control.set_valign(Gtk.Align.CENTER)
        row.append(control)
        row.set_cursor_from_name("pointer")
        # Make the label an equally large mouse/touch target.
        click = Gtk.GestureClick()
        click.connect("released", lambda *_: control.activate())
        labels.add_controller(click)
    group.append(row)


class _Dialog:
    def __init__(self, icon, version):
        self.es = spanish()
        self.busy = False
        self.result = 0
        self.loop = GLib.MainLoop()
        self.window = Gtk.Window(title="MO2 Revamped · Linux " + version)
        self.window.add_css_class("mo2")
        monitors = self.window.get_display().get_monitors()
        self.compact = any(m.get_geometry().height < 470 for m in monitors)
        if self.compact:
            self.window.add_css_class("compact")
        self.window.set_default_size(620, 360 if self.compact else 468)
        self.window.connect("close-request", self._close)
        keys = Gtk.EventControllerKey()
        keys.connect("key-pressed", self._key)
        self.window.add_controller(keys)

        bar = Gtk.HeaderBar()
        bar.set_title_widget(Gtk.Box())
        logo = Gtk.Image(icon_name="system-software-install-symbolic", pixel_size=24)
        if icon:
            try:
                logo.set_from_paintable(Gdk.Texture.new_from_bytes(GLib.Bytes.new(icon)))
                logo.set_pixel_size(40)
            except GLib.Error:
                pass  # The system icon remains usable even with a damaged package.
        brand = Gtk.Box(spacing=10)
        brand.append(logo)
        name = Gtk.Label(label="MO2 Revamped")
        name.add_css_class("strong")
        brand.append(name)
        release = Gtk.Label(label="Linux " + version)
        release.add_css_class("secondary")
        brand.append(release)
        bar.pack_start(brand)
        self.theme = Gtk.Button()
        self.theme.connect("clicked", lambda *_: self._theme(not self.dark))
        bar.pack_end(self.theme)
        self.window.set_titlebar(bar)
        self.css = Gtk.CssProvider()
        Gtk.StyleContext.add_provider_for_display(self.window.get_display(), self.css,
                                                  Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        settings = Gtk.Settings.get_default()
        # Prefer the same dark default as MO2 under Proton unless the desktop
        # explicitly requests light.
        light = (settings.find_property("gtk-interface-color-scheme") and
                 settings.get_property("gtk-interface-color-scheme") == Gtk.InterfaceColorScheme.LIGHT)
        self._theme(not light)

    def tr(self, es, en):
        return es if self.es else en

    def _theme(self, dark):
        self.dark = dark
        if hasattr(self.css, "load_from_string"):
            self.css.load_from_string(_style(dark))
        else:
            self.css.load_from_data(_style(dark).encode())
        self.theme.set_icon_name("weather-clear-symbolic" if dark else "weather-clear-night-symbolic")
        label = self.tr("Tema claro", "Light theme") if dark else self.tr("Tema oscuro", "Dark theme")
        self.theme.set_tooltip_text(label)
        self.theme.update_property([Gtk.AccessibleProperty.LABEL], [label])

    def _page(self, heading, subtitle="", *, selectable=False):
        main = _column()
        scroll = Gtk.ScrolledWindow(vexpand=True)
        scroll.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        body = _column(3 if self.compact else 6)
        body.add_css_class("body")
        body.append(_label(heading, "heading", selectable=selectable))
        if subtitle:
            body.append(_label(subtitle, "secondary", selectable=selectable))
        self.group = _column()
        self.group.add_css_class("group")
        body.append(self.group)
        scroll.set_child(body)
        main.append(scroll)
        self.footer = Gtk.Box(spacing=10)
        self.footer.add_css_class("footer")
        spacer = Gtk.Box(hexpand=True)
        self.footer.append(spacer)
        main.append(self.footer)
        self.window.set_child(main)

    def _button(self, label, callback, primary=False):
        button = Gtk.Button(label=label)
        button.connect("clicked", callback)
        self.footer.append(button)
        if primary:
            button.add_css_class("primary")
            self.primary = button
            button.grab_focus()
        return button

    def _close(self, *_):
        if not self.busy:
            self.loop.quit()
        return True

    def _key(self, controller, key, *_):
        if key == Gdk.KEY_Escape:
            self.window.close()
            return True
        return False

    def run(self):
        self.window.present()
        try:
            self.loop.run()
        finally:
            Gtk.StyleContext.remove_provider_for_display(self.window.get_display(), self.css)
            self.window.destroy()
        return self.result


class _Assistant(_Dialog):
    def __init__(self, *, action, can_rollback, destination, games, proton_ready, icon,
                 perform, launch, version="1.0.0-rc.1", set_spanish=None, cancel_wait=None):
        self.perform, self.launch = perform, launch
        self.set_spanish, self.cancel_wait = set_spanish, cancel_wait
        self.action, self.can_rollback = action, can_rollback
        self.destination, self.games, self.proton_ready = str(destination), games, proton_ready
        self.prepare = bool(games) or action != "install"
        self.stop_requested = False
        super().__init__(icon, version)
        self.language = Gtk.Button()
        self.language.connect("clicked", self._language)
        if set_spanish:
            self.window.get_titlebar().pack_end(self.language)
        self._confirm()

    def _language(self, *_):
        self.es = not self.es
        self._theme(self.dark)
        self._confirm()

    def _confirm(self):
        tr = self.tr
        self.language.set_label(tr("English", "Español"))
        self.language.set_tooltip_text(tr("Cambiar a inglés", "Switch to Spanish"))
        install = self.action == "install"
        self._page(tr("Instalar en Linux", "Install on Linux") if install else
                   tr("Gestionar la instalación", "Manage installation"),
                   tr("Cierra tus juegos. MO2 se añadirá al menú de aplicaciones.",
                      "Close your games first. MO2 will appear in the applications menu.") if install else
                   tr("Cierra MO2 y los juegos. Se conservarán tus mods, perfiles y descargas.",
                      "Close MO2 and all games. Mods, profiles and downloads are kept."))
        _row(self.group, "folder", tr("Carpeta de destino", "Destination folder"),
             self.destination, selectable=True)
        if install:
            _row(self.group, "application-x-executable", "Proton Experimental",
                 tr("Disponible en Steam", "Available in Steam") if self.proton_ready else
                 tr("Steam te pedirá que confirmes la descarga.", "Confirm the download in Steam when prompted."))
            if self.games:
                check = Gtk.CheckButton(active=self.prepare)
                title = tr("Preparar los juegos de Steam", "Prepare Steam games")
                check.update_property([Gtk.AccessibleProperty.LABEL], [title])
                check.connect("toggled", self._prepare)
                _row(self.group, "input-gaming", title, "  ·  ".join(self.games), check)
                note = tr("Solo se crearán los prefijos de Proton que falten.",
                          "Only missing Proton prefixes will be created.")
                check.set_tooltip_text(note)
            else:
                _row(self.group, "input-gaming", tr("Solo MO2", "MO2 only"),
                     tr("Podrás elegir un juego al crear tu instancia.",
                        "Choose a game when you create your instance."))
        else:
            first = None
            for key, title, detail, icon in (
                ("update", tr("Actualizar", "Update"),
                 tr("Instala los archivos de este paquete.", "Install the files in this package."), "view-refresh"),
                ("rollback", tr("Volver a la versión anterior", "Restore previous version"),
                 tr("Recupera la copia guardada al actualizar.",
                    "Restore the backup made during the last update."), "edit-undo"),
            ):
                if self.can_rollback or self.action == key:
                    control = None
                    if self.can_rollback:
                        control = Gtk.CheckButton()
                        if first:
                            control.set_group(first)
                        else:
                            first = control
                        control.set_active(self.action == key)
                        control.update_property([Gtk.AccessibleProperty.LABEL], [title])
                        control.connect("toggled", self._choose, key)
                    _row(self.group, icon, title, detail, control)
        self._button(tr("Cancelar", "Cancel"), lambda *_: self.window.close())
        self._button(self._verb(), self._start, True)

    def _prepare(self, check):
        self.prepare = check.get_active()

    def _choose(self, check, key):
        if check.get_active():
            self.action = key
            self.primary.set_label(self._verb())

    def _verb(self):
        return {"install": self.tr("Instalar", "Install"), "update": self.tr("Actualizar", "Update"),
                "rollback": self.tr("Restaurar", "Restore")}[self.action]

    def _start(self, *_):
        if self.busy:
            return
        self.busy = True
        self.window.set_deletable(False)
        self.language.set_visible(False)
        if self.set_spanish:
            self.set_spanish(self.es)
        tr = self.tr
        self._page({"install": tr("Instalando MO2 Revamped", "Installing MO2 Revamped"),
                    "update": tr("Actualizando MO2 Revamped", "Updating MO2 Revamped"),
                    "rollback": tr("Restaurando la copia", "Restoring the backup")}[self.action],
                   tr("Deja que el proceso termine antes de abrir MO2.",
                      "Wait for the process to finish before opening MO2."))
        box = _column(14)
        box.add_css_class("entry")
        self.status = _label(tr("Preparando…", "Preparing…"))
        self.bar = Gtk.ProgressBar(show_text=True)
        box.append(self.status)
        box.append(self.bar)
        self.group.append(box)
        self.cancel = self._button(tr("Dejar de esperar", "Stop waiting"), self._stop_wait)
        self.cancel.set_visible(False)
        threading.Thread(target=self._worker, name="mo2-setup").start()

    def _stop_wait(self, *_):
        self.cancel.set_sensitive(False)
        self.stop_requested = True
        self.cancel_wait()

    def _worker(self):
        def report(percent, message, waiting=False):
            GLib.idle_add(self._progress, percent, message, waiting)
        try:
            result = self.perform(self.action, report, only_mo2=not self.prepare)
        except Exception as exc:
            if self.stop_requested and isinstance(exc, InterruptedError):
                GLib.idle_add(self._cancelled)
            else:
                GLib.idle_add(self._finish, str(exc) or type(exc).__name__, True)
        else:
            GLib.idle_add(self._finish, result, False)

    def _progress(self, percent, message, waiting):
        self.status.set_text(message)
        self.bar.set_fraction(max(0, min(percent / 100, 1)))
        self.cancel.set_visible(bool(waiting and self.cancel_wait))

    def _cancelled(self):
        self.busy = False
        self.window.set_deletable(True)
        self.window.close()

    def _finish(self, message, failed, launch_error=False):
        self.busy = False
        self.window.set_deletable(True)
        self.result = int(failed)
        tr = self.tr
        if failed:
            heading = (tr("No se pudo abrir MO2", "Could not open MO2") if launch_error else
                       tr("No se pudo completar la operación", "Operation could not be completed"))
            detail = tr("Detalles", "Details")
        else:
            heading = tr("MO2 Revamped está listo", "MO2 Revamped is ready")
            detail = tr("Resumen", "Summary")
        self._page(heading, self.destination, selectable=failed)
        _row(self.group, "dialog-warning" if failed else "object-select", detail, message, selectable=True)
        self._button(tr("Cerrar", "Close"), lambda *_: self.window.close(), failed)
        if not failed:
            self._button(tr("Abrir MO2", "Open MO2"), self._open, True)

    def _open(self, *_):
        try:
            self.launch()
        except Exception as exc:
            self._finish(str(exc), True, launch_error=True)
        else:
            self.window.close()


def error(message, icon=None, version="1.0.0-rc.1"):
    """Show an error that prevented setup from starting, even if the package is unreadable."""
    dialog = _Dialog(icon, version)
    dialog.result = 1
    dialog.window.set_default_size(580, 315)
    tr = dialog.tr
    dialog._page(tr("No se pudo iniciar el instalador", "Could not start setup"), selectable=True)
    _row(dialog.group, "dialog-warning", tr("Detalles", "Details"), str(message), selectable=True)
    dialog._button(tr("Cerrar", "Close"), lambda *_: dialog.window.close(), True)
    return dialog.run()


def run(**kwargs):
    """Call on the main thread after available(). Installer work runs off the GUI thread."""
    return _Assistant(**kwargs).run()

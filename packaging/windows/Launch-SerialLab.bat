@echo off
setlocal
set "ROOT=%~dp0"
set "PATH=%ROOT%;%PATH%"
set "GSETTINGS_SCHEMA_DIR=%ROOT%share\glib-2.0\schemas"
set "GDK_PIXBUF_MODULEDIR=%ROOT%lib\gdk-pixbuf-2.0\2.10.0\loaders"
set "GDK_PIXBUF_MODULE_FILE=%ROOT%lib\gdk-pixbuf-2.0\2.10.0\loaders.cache"
if not exist "%GDK_PIXBUF_MODULE_FILE%" (
    "%ROOT%gdk-pixbuf-query-loaders.exe" > "%GDK_PIXBUF_MODULE_FILE%"
)
start "" "%ROOT%SerialLab.exe"

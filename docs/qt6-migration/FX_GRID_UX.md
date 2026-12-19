# FX Grid - Diseno de interfaz (Fase 2B.6)

## Principios

- Reutiliza el modulo QML compartido `Dawai.Studio`, tokens A1 Modular Dark (`Theme.qml`), tipografia Inter, iconos Lucide y acento naranja.
- Reutiliza `GraphCanvasItem` (Scene Graph C++ con un unico `QSGGeometryNode`) y `components/GraphCanvas.qml`, ahora con controlador generico (`QObject*` + proxy interno para `RoutingController` y `FxGridController`).
- No mantiene estado musical duplicado: cada accion emite un comando `fxgrid.*` via `DispatcherClient`; la vista se reconcilia desde `fxgrid.describe`, snapshot y ChangeSets `fxgrid`.
- No simula telemetria: los medidores muestran datos reales de `fxgrid.get_levels` o estado honesto `Sin motor/telemetria`.

## Superficie `FxGridSurface.qml`

1. **Barra superior FX Grid:** selector de dispositivo (`app.fxGrid.instances`), boton Bypass, Undo/Redo, busqueda de nodos en canvas, zoom -, zoom +, fit, chip `VALIDO/INVALIDO`, chip `PDC <samples> (<ms>)`, toggle inspector.
2. **Segunda fila:** campo de ruta de preset + `Guardar` + `Cargar` (comandos `fxgrid.save_preset/load_preset`), chip de Live Follow, resumen de motor, boton `Crear Master FX`.
3. **Module Library (izquierda):** filtro de texto, filtro por categoria, lista de tipos reales desde `fxgrid.list_node_types`; clic anade nodo al dispositivo actual. Muestra nombre, categoria y `typeId`.
4. **Canvas central (`GraphCanvas`):** nodos con color por categoria, puertos de entrada/salida, cables con flecha, cables de modulacion/sidechain diferenciados, estados de seleccion/hover/bypass, highlights de Live Follow, etiquetas Inter con controles resumidos del nodo y medidores L/R reales. Drag de nodos actualiza `fxgrid.update_node_metadata` (visual-only); arrastrar desde salida a entrada conecta por `fxgrid.connect`.
5. **Inspector (derecha):**
   - Nodo seleccionado: nombre, tipo, categoria, descripcion, latencia PDC, botones Bypass, Duplicar, Eliminar.
   - Parametros reales generados por tipo: slider normalizado 0..1 para Float/Integer (calcula valor real), CheckBox para Boolean, ComboBox para Enum; parametros estructurales editables mediante comandos (recompilan) y mapeables a macro.
   - Telemetria real del nodo: medidores L/R (dB), RMS, GR, clipping, estado; osciloscopio Canvas con waveform real de 256 muestras cuando el nodo es `fx.oscilloscope` y hay motor.
   - Conexion seleccionada: resumen origen:puerto -> destino:puerto, tipo de senal, feedback/ganancia, PDC y boton Desconectar.
   - **Modulacion / automatizacion:** tarjeta `MODULACION / AUTOMATIZACION` con las conexiones de modulacion entrantes reales del nodo seleccionado (p. ej. `LFO -> mod`), lanes de automatizacion del grafo (`fxgraph.automationLanes`) y del proyecto (`automation.list` filtrado por `trackId`/`effectId`, `fxgridParam` y `fxgridMacro` mapeadas al nodo) con contador de puntos; etiquetas `MOD`/`AUTO` en parametros y `AUTO n pts` en macros automatizadas; estado vacio honesto si no hay nada.
   - **Macros:** lista de macros reales con slider de valor, boton Mapear/Seleccionar; crear macro con nombre; cuando hay macro seleccionado cada parametro ofrece `-> Macro`.
6. **Device Rack:** tarjeta FX Grid en el editor Device Rack con contador de dispositivos, botones `Abrir FX Grid`, `Crear en pista seleccionada` y `Crear en Master`.
7. **Live Follow:** pestana `FX Grid` en el editor contextual; `EditorTarget::FxGrid` disponible (`fx_grid`). Los ChangeSets `fxgrid` navegan al editor, focalizan nodo/conexion y resaltan entidades; respeta pausa visual, Free Navigation, superficies y resync/reconnect. `FxGridSurface` tambien enfoca via `followContext.fxGridId/fxGridEntityType`.

## Acciones de arnes local de validacion (`src/ui/main.cpp`)

`state` expone estado FX Grid completo (instancias, dispositivo actual, nodos con controles/latencia/levels/highlight, conexiones, macros, validez, PDC, engine, levels revision). Acciones de presentacion equivalentes a la UI: `fxgrid_select_instance`, `fxgrid_select_node`, `fxgrid_select_connection`, `fxgrid_clear_selection`, `fxgrid_set_inspector`, `fxgrid_refresh`, `fxgrid_set_preset_path`, `fxgrid_set_macro_selected`, `fxgrid_fit`, `fxgrid_fit_selection`, `fxgrid_zoom_in/out`, `fxgrid_focus_entity`, `fxgrid_search`.

## Capturas reales de evidencia

21 capturas de ventana real (RHI OpenGL, plataforma windows) en `docs/qt6-migration/phase2b6/`:

- Resoluciones: `fxgrid_1280x720_parallel_compressor.png`, `fxgrid_1920x1080_parallel_compressor.png`, `fxgrid_2560x1440_parallel_compressor.png`, `fxgrid_dpi150.png`.
- Presets/grafos: `fxgrid_vocal_processing_chain.png`, `fxgrid_modulated_filter_lfo.png`, `fxgrid_mid_side_processing.png`, `fxgrid_dry_wet_reverb.png`, `fxgrid_sidechain_dynamics.png`, `fxgrid_stereo_delay.png`, `fxgrid_warm_saturation.png`.
- Inspector/macros: `fxgrid_vocal_compressor_inspector.png`, `fxgrid_vocal_eq_inspector.png`, `fxgrid_macros_panel.png`, `fxgrid_bypass_active.png`.
- Telemetria/reproduccion: `fxgrid_playback_meters.png`, `fxgrid_playback_oscilloscope.png`, `fxgrid_meters_oscilloscope_offline.png`.
- Live Follow: `fxgrid_live_follow_node.png`, `fxgrid_follow_paused.png`.
- Integracion: `fxgrid_device_rack_entry.png`.

## Limites de UI

- Shell de validacion 2B.6, no UI final de producto Fase 3.
- La edicion de conexiones desde el canvas usa el puerto primario de salida y primera entrada libre; el inspector y MCP/API permiten editar todos los puertos con precision (p.ej. sidechain/mod/mixer multi-puerto).
- Los editores nativos de plugins no se abren desde FX Grid; el inspector edita `param1..param8`.
- El canvas Scene Graph requiere RHI OpenGL en Windows para dibujar geometria personalizada; en `offscreen` las pruebas Qt verifican modelo/controller y cargan la superficie sin capturas de pixeles.

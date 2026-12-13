# DESIGN_SYSTEM v2 — DAWAI Studio (identidad profesional propia)

Reemplaza y amplía el sistema anterior. Referencias de calidad (Ableton/FL/Cubase) sin copiar ninguna interfaz. Implementación Win32/GDI a medida en `src/gui_studio_main.cpp`. La GUI clásica (`src/gui_main.cpp`) queda como referencia funcional hasta que Studio la cubra al 100 %.

## 1. Paleta (tokens)

| Token | Valor | Uso |
|---|---|---|
| `bg0` | `#18191E` | Fondo de ventana |
| `bg1` | `#1E2026` | Lienzos (Session/Arrangement/Piano/Mixer) |
| `panel` | `#23242C` | Barras, cards, strips |
| `panel2` | `#2B2D37` | Controles, celdas vacías |
| `line` | `#3A3D4A` | Bordes y separadores (1 px, único color de borde) |
| `grid` | `#2E3140` | Rejillas musicales (más tenue que `line`) |
| `text` | `#E9EBF1` | Texto principal |
| `dim` | `#9196A5` | Secundario, placeholders, metadatos |
| `accent` | `#FF8F2B` | **Único acento**: Play activo, pestaña activa, playhead, selección musical |
| `sel` | `#FFB246` | Hover de acento / peak-hold |
| `green` | `#58CD82` | Audio, OK, niveles sanos |
| `blue` | `#52A2F0` | MIDI secundario, info |
| `red` | `#F05656` | Rec, mute, clipping, error |
| `track[]` | 8 colores fijos | Identidad por pista (kick=naranja…), nunca aleatorios |

Semántica: el color de pista identifica; el naranja marca **estado activo**, no decoración. Verde = audio/ok, rojo = peligro/mute, azul = MIDI/info. Prohibido introducir un noveno color de pista o un segundo acento.

## 2. Tipografía (escalas fijas)

| Rol | Fuente | Tamaño |
|---|---|---|
| Display (logo) | Segoe UI Bold | 24 |
| Título vista/panel | Segoe UI Bold | 13 |
| Cuerpo | Segoe UI | 13 |
| Caption/metadato | Segoe UI | 11 |
| Mono (tiempos/valores) | Consolas | 11 |
| Micro (hints) | Consolas | 10 |

Regla: los valores numéricos siempre en mono; los nombres en UI; jamás mono para párrafos.

## 3. Espaciado / radios / bordes / elevación

- Unidad base **4 px**; paddings permitidos: 4/8/12/16/24. Nada intermedio.
- Radios: controles 4, cards 6, píldoras 8. Máximo 8 (prohibidas las tarjetas "bubblegum").
- Bordes: 1 px `line` en reposo, 1 px `accent` en activo/seleccionado. Sin doble borde.
- Elevación GDI: panel elevado = fill `panel` + borde `line` + línea inferior de 2 px `bg0` (sombra simulada). Sin gradientes decorativos.

## 4. Iconografía (dibujada, unificada)

Glifos de 12 px en trazo de 2 px, color `dim` (activo: `accent` o `bg` sobre acento): play (triángulo), stop (cuadrado), rec (círculo), render (onda), save/load (bandeja/flecha), settings (engranaje simplificado), buscar (lupa), más/menos, M/S. Sin emojis, sin iconos de sistema mezclados.

## 5. Estados interactivos (obligatorios en todo control)

| Estado | Tratamiento |
|---|---|
| normal | fill `panel2`, borde `line`, texto `text`/`dim` |
| hover | borde `sel`, cursor mano, hint en barra de estado |
| pressed | fill mezclado hacia `bg0` 20 % |
| active/selected | borde `accent` + etiqueta en `accent` |
| disabled | texto `dim` 60 %, sin hover |
| loading | texto "…" + spinner de 4 cuadros (timer) |
| error | borde `red` + toast rojo |
| success | toast verde 2,5 s, sin color permanente |

## 6. Componentes (única implementación, `gui_studio_main.cpp`)

`Btn` (primary/ghost/danger/toggle), `Tab`, `FaderV` (drag vertical, rango −60..+24), `Knob` (pan −1..1), `MeterV/MeterH` (segmentos + peak-hold), `ClipCard` (MIDI con mini-notas / audio con waveform, borde blanco = seleccionado), `NoteRect` (brillo ∝ velocity), `StepCell` (rack), `BrowserRow` (franja de color por tipo + label + sub), `LanePoint`, `Toast`, `SectionHead`, `SearchField`. Nada fuera de estos componentes salvo lienzos musicales.

## 7. Animaciones (discretas, sin tocar latencia)

- Transición de vista: fundido 120 ms (alfa del lienzo entrante).
- Toast: desliza 8 px + fundido 150 ms; sale a los 2,5 s.
- Playhead: posición interpolada por timer 80 ms (ya existe).
- Medidores: ataque instantáneo, caída 12 dB/s + peak-hold 800 ms.
- Prohibido: rebotes, parallax, blur animado, cualquier animación en el hilo de audio.

## 8. Reglas de composición

1. Top 64 (transporte+tempo+master) → tabs 36 → contenido → status 30. Sidebar 248 fija a la izquierda.
2. Densidad primero: Session filas 56 px, Mixer strips 116 px, Piano teclas 12 px. Sin tarjetas gigantes ni vacíos injustificados.
3. Todo control ejecuta dispatcher real; el estado de vista (zoom/scroll/herramienta) nunca altera el proyecto y se documenta.
4. Color = identidad de pista; el naranja solo marca actividad/selección.
5. Textos jamás recortados: `substr` con límite por ancho medido, el resto con "…".
6. Sin datos ficticios: medidores del stream/proyecto real; placeholders solo en vacíos ("sin clips", "sin resultados").

## 9. Compatibilidad con fases anteriores

Paleta Fase 5 (`bg #1A1A20`, `accent #FF7A1A`, 8 colores de pista) mapeada 1:1 a los tokens v2. Lo documentado en `REDESIGN_REPORT.md` y `PHASE_5_*` sigue válido como historia; la verdad visual actual es este archivo + capturas `docs/phase7/`.

# UI_UX_SPEC — diseño de interfaz antes de construir cada módulo visual

> Estado: especificación. La GUI actual (Win32 mínima) es andamiaje de
> verificación del dispatcher, **no** esta UI. Nada de lo aquí descrito se
> declara implementado.

## 1. Principios

1. **Primera sesión sin miedo**: cero jerga sin explicar; cada control con
   ayuda contextual (qué hace, para qué, consecuencias).
2. **Potencia visible progresivamente**: modo principiante (subconjunto
   guiado) → avanzado (todo). Nunca esconder funciones «por seguridad».
3. **Una sola verdad visual**: la UI lee el Project Engine; editar con IA a
   la vez se refleja al instante (panel de actividad de agentes).
4. **Búsqueda global = registro de herramientas**: Ctrl+K busca funciones
   por nombre/descripción del mismo catálogo que usa la API.
5. Identidad propia: referencias (FL/Ableton/Studio One/Cubase/Bitwig) solo
   para convenciones; paleta/tipografía/iconografía propias.

## 2. Espacios de trabajo (spec §3.2)

Inicio · Producción · Arrangement · Piano Roll · Mixer · Audio Editor ·
Plugin Browser · Automation · Recording · Analysis · Mastering ·
Project Management. Cambiables con atajo y conmutable por agente (vía API).
Cada espacio: layout guardable, paneles redimensionables, escala DPI-aware,
tema claro/oscuro de alto contraste.

## 3. Modo principiante / avanzado

| | Principiante | Avanzado |
|---|---|---|
| Paneles | Solo los del flujo guiado | Todos, personalizables |
| Terminología | Glosario integrado, tooltips largos | Técnica precisa |
| Sugerencias | Recomendaciones contextuales (Tutor) | Silenciables |
| Proyectos | Plantillas y ejercicios | Completo |

Cambio de modo sin perder proyecto ni ajustes. Por defecto: principiante
en la primera apertura; avanzado recomendado tras completar el tutorial base.

## 4. Componentes obligatorios por espacio (resumen de diseño)

- **Inicio**: continuar proyecto, plantilla «primera producción», acceso al Centro de aprendizaje.
- **Arrangement**: clips multipista, regiones/marcadores (ya en el modelo), zoom, edición por lotes.
- **Piano Roll**: zoom H/V, escalas, cuantizar, velocidad/expresión, patrones audibles. (La base actual dibuja/edita notas; esto es el objetivo.)
- **Mixer**: canales/buses/sends, medidores, PDC visible, cadenas de efectos (hoy: gain/pan/mute/solo/sends).
- **Plugin Browser**: escaneo/indexación con estado de validación real por plugin; Nexus visible solo si está instalado y verificado.
- **Automation**: lanes para cualquier parámetro, curvas, generación asistida con previsualización y deshacer.
- **Recording**: selección de entrada, tomas, comping (pendiente de motor).
- **Analysis/Mastering**: espectro, LUFS BS.1770 (cuando exista, no la estimación actual), A/B con referencias.
- **Project Management**: versiones, historial, recursos, backups, recuperación.

## 5. Accesibilidad y teclado

Todos los comandos de la GUI tienen equivalente en el registro de
herramientas (comprobable automáticamente). Atajos configurables y
exportables; foco visible; navegación por teclado en listas y piano roll;
zoom de interfaz 100–200 %; objetivos táctiles ≥ 32 px en modo principiante.

## 6. Orden de construcción visual

Ningún módulo visual se construye sin su sección en este documento
ampliada con mocks. Primero: shell + Inicio + Arrangement/Piano Roll base
(reutilizando el dispatcher), validado con usuarios noveles antes de seguir.
La tecnología de GUI se decide según ENGINEERING_DECISIONS §1 (Qt LGPL
dinámica vs framework propio), con prototipo desechable de ambos.

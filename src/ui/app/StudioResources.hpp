#pragma once
// Registro de recursos tipograficos de DAWAI Studio (Inter, OFL 1.1).
#include <QString>

namespace daw::ui {

// Carga la fuente Inter incluida en el modulo QML (idempotente).
// Devuelve la familia registrada ("Inter") o cadena vacia si fallo.
QString registerStudioFonts();

} // namespace daw::ui

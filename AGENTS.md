# AGENTS — ESP32_SALUS

Firmware clásico de SALUS. Verificar el entorno PlatformIO, la compatibilidad
UART con la Jetson, RC y failsafe. Registrar las pruebas HIL que correspondan.
No flashear ni actuar sobre el hardware sin pedido explícito del operador
y E-stop accesible. Preservar calibraciones y configuración persistida.

## Issues y tablero de SALUS

Usar el único [Project SALUS · Desarrollo y validación](https://github.com/orgs/Seguridad-Autonoma/projects/1)
de `Seguridad-Autonoma` para coordinar los repositorios. El tablero indica
prioridades y estado. El issue conserva el alcance, las decisiones y la evidencia.

1. **Al retomar trabajo**, consultar la tarjeta, el issue, los comentarios y los
   PR vinculados. Buscar por síntoma en la organización antes de crear otro.
   Los cierres administrativos del 21/12/2026 conservan antecedentes. Seguir
   sus enlaces al issue vigente. No asumir que el fallo se resolvió.
2. **Al registrar trabajo acordado**, usar el repositorio dueño del cambio
   (`salus_robot` para ROS, `ESP32_SALUS` para firmware clásico, `cockpit` para UI).
   Crear tareas separadas y enlazadas si tienen entregas independientes.
   Usar `[P1] Área · Resultado esperado`, contexto, criterios verificables y
   antecedentes. Añadir el issue al Project y verificar que aparece una sola vez.
   Las consultas puntuales y las ideas sin alcance no requieren tarjeta.
3. **Al avanzar**, mover la tarjeta según el estado real. Vincular el PR con
   `Refs Seguridad-Autonoma/repositorio#número` si quedan pruebas pendientes.
   Evitar el cierre automático al fusionar en esos casos. Registrar bloqueos,
   dependencia y próximo paso en el issue.
4. **Al entregar**, distinguir cambios locales, integración, despliegue y
   validación. Anotar versión, pruebas, resultado y limitaciones sin secretos.
   Cerrar y comprobar **Terminado** solo cuando se cumplan los criterios.
   Si se consolida o descarta una tarea, documentar el motivo y el destino.
   Informar al operador el enlace, estado y siguiente paso.

**Estados** · Pendientes → Próximos → En desarrollo → En validación → Terminado.
Pendientes incluye trabajo pospuesto. Próximos reúne lo seleccionado. Usar
En desarrollo durante la investigación o implementación y En validación cuando
falten comprobaciones de software, banco, simulación o campo.

**Prioridad** · P0 compromete la seguridad o impide operar. P1 impide completar
una patrulla correctamente. P2 mejora funcionamiento, rendimiento o estabilidad.
P3 corresponde a mejoras futuras u opcionales.

Respetar el alcance autorizado. Una tarjeta no habilita despliegues, movimiento
ni pruebas reales. En consultas de solo lectura no modificar GitHub. Si falta
acceso al Project, avanzar en lo permitido e informar qué quedó sin sincronizar.

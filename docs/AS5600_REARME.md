# AS5600 · Recuperación de la dirección sin reinicio

Estudio de lógica del 21/12/2026. El único cambio operativo en esta revisión
es la tolerancia a un segundo rechazo aislado después de recuperar Ready.
La política de los pulsos de compensación del modo 5 sigue siendo independiente.

## Qué queda bloqueado

SensorTrip y StaleTrip permanecen en RAM hasta reiniciar. El control de
tracción exige freno completo e inhibe acelerador, incluidos RC y PWM de banco.
Es una orden al actuador, sin confirmación física del frenado. La bandera
ESTOP de telemetría también puede provenir de una parada UART. La máscara
0xF3 agrupa Holding y SensorTrip. Ninguna de las dos basta para autorizar rearme.

En src/pid.cpp una lectura inválida detiene el puente en control normal.
Con ángulo válido el PID puede volver a mover la dirección incluso con
tracción bloqueada. La consigna puede provenir de UART o RC. Una orden de
dirección cero puede provocar centrado. En src/quad_functions.cpp los overrides
se anulan localmente por ciclo durante el bloqueo. Pueden seguir configurados.
No alcanza con borrar el estado de SteeringInterlock.

## Comparación en host

Con cadencia de 30 ms, dos errores a 30, 60 o 90 ms entre sí dispararon
protección. A 120, 150, 300, 600, 900 y 990 ms, con muestras buenas intermedias,
los tres tipos de rechazo ensayados recuperaron sin freno completo por sensor.
Se probaron palabra corrupta, lectura ausente y salto angular. También se
verificaron el límite de 119/120 ms para recuperar, la ventana móvil
999/1000/1001 ms y el desborde de millis.

El estudio externo al firmware usa el filtro y el bloqueo reales. Supone
evidencia de estacionamiento como entrada booleana. Con al menos 60 muestras
Good continuas durante 2 s, a 30 ms se alcanza el criterio en la muestra 68
(2010 ms desde la primera). Un hueco de 120 ms, otro rechazo o perder la
evidencia reinicia la observación. También pasa un ángulo congelado plausible.
Un desplazamiento sostenido de 352 cuentas desde la última referencia queda
rechazado por AngleGuard. No descartar automáticamente esa referencia.
Los umbrales del estudio son tentativos. No se midieron actuadores ni latencias.

## Recomendación para una segunda etapa

1. Al entrar en bloqueo conservar causa, arranque e identificador de incidencia.
   Mantener freno y cortar también el puente durante la evaluación. Cancelar
   calibración, compensación, overrides y consignas pendientes en ambos extremos.
   Conservar activas todas las paradas independientes.
2. Observar sin liberar. Exigir navegación detenida, RC y UART en neutro,
   enlace fresco, ausencia de conflicto de límites, sin OTA, ángulo coherente
   y reposo confirmado con evidencia independiente del Hall. Un Hall sin
   pulsos también puede estar averiado. Ante StaleTrip investigar además
   temporización y salud de la tarea. Ante falta de evidencia conservar bloqueo.
3. Exigir verificación supervisada de respuesta real del ángulo y sentido con
   tracción aislada en banco. No iniciar movimientos de prueba automáticos.
   Un valor constante o el estado del imán por sí solos no prueban respuesta.
4. Tras validar en banco, prever una solicitud explícita de rearme de un solo
   uso ligada a placa, arranque e incidencia, con confirmación de la ESP32.
   Revalidar localmente las condiciones al aceptar. Descartar solicitudes
   tardías, repetidas o previas a una recaída. Ante pérdida de enlace o
   respuesta incierta mantener la parada y consultar el estado.
5. Volver únicamente a detenido con freno retenido. Separar la habilitación
   de marcha, exigir orden nueva y evitar que un comando anterior se repita.
   El formato actual de movimiento v2 carece de época o secuencia para
   distinguir una retransmisión vieja. Resolver esa frontera antes de habilitar
   el rearme remoto. No liberar ESTOP por recuperar el sensor.

El servicio opcional rearm_remote_stop de salus_control gestiona la parada
remota de ROS. No rearma el bloqueo del AS5600. No se agregó ningún comando
de desbloqueo ni se modificó la Jetson.

## Reproducción sin hardware desde la raíz del firmware

```bash
python3 tools/tests/steering_interlock_regression.py
tmpdir=$(mktemp -d)
g++ -std=c++11 -Iinclude tools/tests/steering_rearm_study.cpp -o "$tmpdir/study"
"$tmpdir/study"
```

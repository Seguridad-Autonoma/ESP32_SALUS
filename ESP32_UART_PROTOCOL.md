# SALUS-UART-ESP32-RPI-V2

Documento canónico del protocolo UART entre ESP32 y Raspberry Pi para control y telemetría.

## Estado de versión

- Protocolo: `SALUS-UART-ESP32-RPI-V2`
- Fecha de actualización: `2026-12-21`
- Fuente de verdad: `/home/leo/codigo/aeye-ros-workspace/src/sensores/ESP32_UART_PROTOCOL.md`
- Espejos obligatorios:
  - `/home/leo/codigo/ESP32_SALUS/ESP32_UART_PROTOCOL.md`
  - `/home/salus/codigo/RASPY_SALUS/ESP32_UART_PROTOCOL.md`

## 1. Transporte físico

- Enlace: UART0 ESP32 <-> UART Raspberry Pi
- Pines ESP32: `TX=GPIO1`, `RX=GPIO3`
- Velocidad: `115200`
- Formato: `8N1`
- Paridad: `none`
- Flow control: `none`

## 2. Tramas

### 2.1 Pi -> ESP32 (7 bytes)

Estructura:

1. `0xAA`
2. `ver_flags`
3. `steer_i8`
4. `speed_cmd_lsb`
5. `speed_cmd_msb`
6. `brake_u8`
7. `crc8`

`ver_flags`:

- nibble alto: versión (esperada `2`)
- nibble bajo:
  - bit0: `ESTOP`
  - bit1: `DRIVE_EN`
  - bit2: `REV_REQ` (solicita reversa para comando de velocidad)
  - bit3: `HAZARD` (solicita luz naranja de emergencia; actualmente se decodifica sin efecto físico porque la baliza está deshabilitada)

Codificación de `speed_cmd_u16`:

- little-endian
- unidades: `m/s x100`
- ejemplo: `2.50 m/s` -> `250` -> `0x00FA` -> bytes `FA 00`

Semántica de velocidad firmada:

- `signed_speed_cmd = (REV_REQ ? -1 : +1) * speed_cmd_u16`
- El PID de velocidad en ESP32 usa magnitud (`abs`) y el sentido lo resuelve el relé de reversa.
- Si `DRIVE_EN=0`, frame stale o `target=0`, la dirección efectiva vuelve a `FWD`.

Rangos esperados:

- `steer_i8`: `-100..100`
- `brake_u8`: `0..100`

### 2.2 ESP32 -> Pi (8 bytes)

Estructura:

1. `0x55`
2. `status_flags`
3. `speed_meas_lsb`
4. `speed_meas_msb`
5. `steer_meas_lsb`
6. `steer_meas_msb`
7. `brake_applied_u8`
8. `crc8`

Codificación de campos:

- `speed_meas_u16` (LE): velocidad Hall en `m/s x100` (magnitud absoluta)
  - `0xFFFF`: N/A (Hall no válido)
- `steer_meas_i16` (LE): ángulo de dirección centrado en `deg x100`
  - relativo a `adjustedCenterDeg`
  - `-32768`: N/A (sensor/runtime no válido)
- `brake_applied_u8`: freno aplicado real (`0..100`)

`status_flags`:

- bit0: `READY`
- bit1: `ESTOP_ACTIVE`
- bit2: `FAILSAFE_ACTIVE`
- bit3: `PI_FRESH`
- bit4-5: `CONTROL_SOURCE`
  - `00`: NONE
  - `01`: PI
  - `10`: RC
  - `11`: TEL
- bit6: `OVERSPEED_ACTIVE`
- bit7: alerta de sensores o bloqueo de tracción (ver extensión 0xF3)

## 3. CRC

- Tipo: CRC-8 Dallas/Maxim
- Polinomio: `0x31`
- Init: `0x00`
- Procesamiento: MSB-first
- Cobertura:
  - Pi->ESP32: bytes `0..5`
  - ESP32->Pi: bytes `0..6`

## 4. Cadencias y frescura

- TX ESP32 (`0x55`): `100 Hz` (cada `10 ms`)
- Freshness de control Pi en firmware: `<=120 ms`

## 5. Semántica de control en firmware

- Pi fresca + `DRIVE_EN=1` -> control de velocidad por PID Hall con target firmado derivado de `speed_cmd_u16 + REV_REQ`.
- `REV_REQ=1` con magnitud >0 solicita `REV`; sin solicitud efectiva (`target=0`, `DRIVE_EN=0`, stale) vuelve a `FWD`.
- `ESTOP=1` -> throttle inhibido y freno 100%.
- Dirección desde Pi usa `steer_i8` cuando frame Pi está fresco.
- `HAZARD=1` -> se decodifica, pero no actúa sobre GPIO: baliza deshabilitada (`HAZARD_ENABLED=false`). El formato, CRC y versión UART no cambian.
- Salida de sentido en `GPIO32`: `LOW=REV`, `HIGH=FWD`. GPIO4 queda sin uso por transistor reportado defectuoso; no se reasigna a baliza.
- Sin frame fresco, el firmware vuelve a ruta RC/local.

## 6. Ejemplos

### 6.1 Pi->ESP32 (v2) ejemplo válido

- `ver_flags=0x22` (`ver=2`, `DRIVE_EN=1`)
- `steer=0`
- `speed_cmd=2.50 m/s` (`0x00FA`)
- `brake=0`

Payload sin CRC:

- `AA 22 00 FA 00 00`

Ejemplo en reversa:

- `ver_flags=0x26` (`ver=2`, `DRIVE_EN=1`, `REV_REQ=1`)
- `speed_cmd=1.20 m/s` (`0x0078`) -> comando efectivo `-1.20 m/s`

### 6.2 ESP32->Pi ejemplo conceptual

Payload sin CRC:

- `55 status speedL speedH steerL steerH brake`

Ejemplo:

- `status=0x19` (`READY`, `PI_FRESH`, `src=PI`)
- `speed=1.75 m/s` (`0x00AF`)
- `steer=-3.20 deg` (`-320` -> `0xFEC0`)
- `brake=12`

## 7. Reglas de sincronización documental

1. Toda modificación inicia en este archivo canónico.
2. Copia textual exacta a los espejos.
3. Actualizar fecha en cada cambio.
4. Validar `diff` entre canónico y espejos antes de commit.

## Retiro de la medición de batería (2026-10-01)

El firmware ya no muestrea GPIO34 ni emite la antigua trama de batería `0x56`.
El UART mantiene los contratos de comando `0xAA` y telemetría de
control `0x55`, sin cambio de versión, tamaños, CRC ni unidades. La Jetson mide
la batería con su backend BMS RS485/USB. Los consumidores ADC antiguos quedan
sin mediciones; deben usar la nueva fuente externa.

## Diagnóstico de dirección v1

Las tramas de control y telemetría conservan el formato y la cadencia. Cada
solicitud AA F1 ocupa 26 bytes y cada respuesta F2 ocupa 25. Tras el marcador, cada byte del
cuerpo se codifica como dos nibbles 0x60..0x6F, alto primero. El cuerpo consta
de operación 0x10 | opcode, ticket uint16 little-endian, ocho bytes de carga
y CRC-8 con el algoritmo anterior. La respuesta se encola después de la
telemetría de control con el TX libre. La separación mínima entre respuestas
es de 250 ms, o de 100 ms para un ObserveSet aceptado en modo 5.

| Opcode | Operación |
|---|---|
| 0 | Estado. Resultado, estado de captura, cantidad, índice de disparo, ciclo LE16, resultado de perfil y ensayo activo. |
| 1, 2, 4 | Armar con máscara (bit 0 neutro, bit 1 inversión), disparar o desarmar. |
| 3 | Leer índice de muestra. Ciclo LE16, objetivo y medición en centésimas de grado AS5600, PWM firmado y flags. FFFF indica medición inválida. Bit 7 indica índice inválido. |
| 5, 10 | Leer ganancias activas o ganancias al disparo. Resultado, Kp/Ki/Kd LE16 en centésimas y flag de ensayo en lectura activa. |
| 6, 7, 9 | Ensayar (0 Kp, 1 Ki, 2 par temporal, duración en segundos), revertir o renovar latido. |
| 8 | Guardar el último perfil individual ensayado y ya revertido, con tracción inhibida y velocidad cero. |
| 11 | Revisión de imagen, ocho caracteres hexadecimales. |
| 12 | Medir ejecución del PID. Carga 0 inicia y 1 termina. Devuelve resultado, ciclos, vencimientos, máximo en µs y cubeta p99 de 100 µs. La cubeta 63 es abierta. |

Resultados 0 aceptado, 1 inválido, 2 ocupado, 3 no disponible. Confirmar cambios
encolados con estado. El ensayo se revierte al perder elegibilidad, superar
dos segundos sin latido o vencer su plazo. El guardado usa un registro NVS
separado y deja intacta la calibración física. Sin perfil guardado rigen las
ganancias de arranque habituales.

### Ensayo temporal de Kp y Ki en la misma trama

El opcode 6 conserva la versión y el CRC. Los selectores 0 y 1 mantienen
el formato anterior de selector, delta porcentual firmado y segundos. El
selector 2 requiere ocho bytes exactos tras el identificador.

| Offset | Contenido |
|---|---|
| 0 | 2 |
| 1 | Cambio de Kp en porcentaje, int8 entre −10 y +10 excepto 0 |
| 2 | Duración entera entre 1 y 60 segundos |
| 3 | Cambio de Ki en porcentaje, int8 entre −10 y +10 excepto 0 |
| 4–7 | 50 49 00 00 en hexadecimal |

El firmware anterior rechaza el selector 2. Se aplica una sola llamada
a setTuningsContinuous al comienzo del control, manteniendo Kd y partiendo
del perfil activo. Se restaura la pareja anterior con 7, al vencer el plazo,
al faltar dos segundos de latido o al perder elegibilidad. El latido 9
no extiende el plazo total. Esta pareja no se guarda en NVS y descarta
el candidato pendiente de guardar de un ensayo previo. Confirmar con 0
y 5 antes y después. En un reset se carga el perfil persistido habitual.
Se rechaza la simultaneidad con la compensación. Los ensayos de ganancias
requieren avance, UART vigente, dirección válida, tracción habilitada,
sin freno, emergencia, bloqueo RC, marcha atrás, interlock ni fin de
carrera. Calibración y guarda OTA cancelan la prueba. No cambian los
plazos de observación ni las órdenes de movimiento.

### Fricción reversible v4 · rama agent/steering-reversible

Solo para desarrollo. Los modos 1 a 3 son pasivos. Los modos 4 y 5 permiten pulsos con autorización renovable sin cambiar ganancias ni NVS. Arranque inactivo. El cliente de desarrollo está en salus_robot, rama agent/steering-observer-uart. Ver docs/runbooks/steering-maintenance.md. En el diagnóstico v1 se aprovechan los tres códigos libres conservando longitud, CRC y cadencia. Requiere comprobar versión compatible en ambos extremos antes de usar. Los campos multibyte son LE.

| Opcode | Datos de solicitud, offsets desde 0 |
|---|---|
| 13 | Byte 0 en 0 para estado o 1 para contadores |
| 14 | Token uint32, secuencia uint16, modo uint8, código uint8 (0 en pasivo). Iniciar con secuencia 1, renovar con valor estrictamente mayor. Modos 1 simple, 2 doble, 3 suave, 4 ensayo activo, 5 patrulla. |
| 15 | Detener el observador e invalidar token. No revierte ensayos de ganancias, que conservan su opcode 7. |

Respuesta de ocho bytes. Resultado v1, modo (0 inactivo), razón (0 arranque, 1 observando, 2 detenido, 3 expirado, 4 inelegible), token uint32 y versión de extensión 4. En consulta de contadores los cinco últimos bytes contienen muestras uint16, ciclos con propuesta uint16 y última propuesta int8. El token identifica la sesión y no autentica al emisor. Usar tickets nuevos para consultar el estado efectivo. Los duplicados inmediatos devuelven el acuse anterior sin extender la sesión. Serializar solicitudes porque v1 tiene una única respuesta pendiente. Confirmar la desactivación mediante una consulta nueva.

El estado reside en RAM. Vence tras 2 s pasivo o 400 ms activo sin renovación, o 60 s desde el inicio en modos 1 a 4. Una pérdida de elegibilidad, calibración, sensor inválido o límite desactiva la observación. No se combina con cambios de ganancia temporales ni guardado. El estado inactivo no modifica el PI existente. Una sesión de observación no demuestra recuperación de firmware.

Se reutilizan el ángulo y el PWM ya calculados. La estimación de reposo de tres diferencias consecutivas de hasta 0,09° reemplaza provisionalmente la velocidad conocida de la simulación. Puede confundir movimiento lento y ruido. El modo 4 usa la transición cuantizada calculada en la Jetson. Validar el detector y la cadencia en banco. No emitir comandos ni inferir mejora física de una reproducción de muestras históricas.

Pruebas locales sin placa desde la raíz del firmware:

```bash
bash tools/test_steering_observer.sh
# Con pyserial y el checkout de desarrollo de salus_robot como argumento
bash tools/test_steering_observer.sh ../salus_robot
g++ -std=c++17 -Iinclude test/steering_diagnostics/host/replay_observer.cpp -o /tmp/salus-replay-observer
/tmp/salus-replay-observer < "$CAPTURA_CSV"
pio run -e esp32dev
```

El CSV de entrada es muestras.csv con cabecera y columnas tiempo relativo, objetivo, medición, PWM firmado y error. La salida cuenta ciclos propuestos por modo. No usar esta compilación para el viaje. Faltan verificación de tiempos, carga, UART física, arranque y recuperación en banco.

### Detalles de actuación temporal

La operación 14 admite en modos 4 y 5 los códigos 128 a 219 y pausa 255. No permite
pasar de pasivo a activo dentro de una sesión. La Jetson elige el código
por curvatura. Restar 128 para obtener el ajuste entero A. El primer pulso
usa 41 % si A < 66 y 40 % en otro caso. Umbral en centésimas de grado
100 + max(0, A − 41). El siguiente ciclo permite extender el pulso con
max(0, 41 − A) % si todavía hay reposo y error del mismo signo. Se conserva
una salida mayor del PI. No invertir el signo del PI. Esperar cinco ciclos
entre inicios de pulso. Las propuestas contadas no confirman el movimiento.

Se evalúa antes de los límites físicos, con avance solicitado desde la
Jetson, sensor válido, enlace fresco, tracción habilitada y sin freno,
bloqueo RC, calibración, límite ni parada. Al perder elegibilidad o vencer
el permiso se descarta la propuesta y se mantiene el control de base.
La operación 15 invalida el token. Confirmar mode=0 mediante 13 con ticket
nuevo. El PI continúa calculándose. No se modifica el integrador al detener
la compensación. Los parámetros guardados previamente no se borran.

### Pausa y recuperación de plan en v3

El código 255 de operación 14 solo se permite durante una sesión de modo 4 o 5
vigente. Anula propuesta, extensión y detector de reposo. El PI sigue trabajando
con sus ganancias de base. El token, el contador de secuencia y el plazo de
60 s se mantienen. La pausa conserva el modo de la sesión.
Para reanudar, el cliente exige dos planes nuevos válidos posteriores al corte
y envía un ajuste normal con secuencia creciente. En pausa también se requieren
renovaciones antes de 400 ms. Si vence, se pierde elegibilidad o se recibe
15, el token deja de servir. La Jetson debe terminar el ensayo. No usar la
pausa como confirmación de apagado. Verificar modo 0 con una consulta nueva.

La activación requiere el cliente y el controlador compatibles en salus_robot.
No hay escrituras automáticas de ganancias ni perfil al arranque. Las ganancias
de base pueden proceder de NVS. El ensayo físico y el presupuesto de tiempo
siguen pendientes de validación. No usar una imagen con revisión sin verificar.

### Patrulla explícita en v4

La operación 14 en modo 5 inicia una patrulla sin plazo absoluto. Requiere
token actual, secuencia 1 y ajuste válido de 128 a 219 o armado en pausa
con 253 o 254 en firmware compatible. El código 255 solo
pausa una sesión vigente. Una renovación exige la secuencia inmediatamente
siguiente. Al aceptar 65535 se cambia el token en la respuesta, sumando uno
módulo 2^32 y saltando el cero. La siguiente secuencia es 1 con el token
nuevo, sin interrupción. Muestras y propuestas se saturan en 65535.
No se puede convertir un ensayo en patrulla ni cambiar de perfil activo
sin detener la sesión. Ensayos de ganancias y guardado quedan excluidos.

Sin renovación válida durante 400 ms el siguiente ciclo o consulta cancela
la sesión, incluso en pausa. Un duplicado no renueva. Se mantiene el PI
de base en todo momento. La operación 15 invalida el token y una lectura
13 con ticket nuevo debe indicar modo 0. Freno, pérdida de avance, sensor
inválido, límites, pérdida de elegibilidad o reinicio no rearman la sesión.
El receptor no autentica al emisor. Mantener el canal restringido.

### Operación 12 con RC opcional

La tarea espera hasta 30 ms y puede despertar antes por RC. Sin RC, consumir
la espera completa es normal. La métrica de ejecución empieza tras esa espera
y termina tras publicar la muestra. El contador indica ciclos afectados
por cálculo superior al presupuesto de 30 ms o intervalo entre inicios de
cálculo >= 60 ms (salto de un período entero). No se cuenta dos veces la
demora de un cálculo largo al despertar en la vuelta siguiente. El primer
intervalo no tiene referencia previa. No se modifica el formato UART.
En sys.rt para PID, overrun aplica el mismo criterio, notifyTimeout no aplica
y loopUs muestra el intervalo real. Conservar el jitter separado. Los intervalos
entre 30 y 60 ms pueden ser tardíos aunque no sumen un salto de período.
El valor histórico 692/692 de 814eda05 contaminado por ausencia de RC no
permite deducir cuántos períodos se perdieron. Repetir en banco en reposo,
con captura y descarga. Exigir cero vencimientos nuevos y aumento del p99
inferior a 1 ms. Conservar la parada y la tracción aislada.

### Sensibilidad al muestreo

Ejecutar python3 tools/tests/pid_interval_replay.py con el directorio
artifacts/polo-pi-1797392435839/esp32cpp-wvJn2bi4 del banco SALUS.
Columnas de salida: pista, retardo, período en µs, picos, RMS de error angular
en grados, recorrido angular por segundo en grados/s. Media de tres registros
por pista. PI 6/6/0 y planta de modelos.csv. La prueba con picos introduce
71,895 ms cada 100 ciclos en diez fases distintas. Frecuencia hipotética.
30,783 ms es una lectura puntual de sys.rt, no la media del Rover.
Resultados en rectas con dos ciclos de retardo, 4,534 a 4,549 grados/s
y 4,561 con picos. En curvas, 4,296 a 4,310 y 4,305. Con retardo fijo
de 60 ms los cambios también son inferiores al 1 %. La reproducción mantiene
consignas grabadas y cambia el muestreo del PI y la planta. No mide error
lateral ni realimentación de Nav2. El recorrido angular incluye giros deseados.

### Diagnóstico de interrupción de perfil 5

El 17/12/2026, trial955-6lIm en Jetson registró 31 confirmaciones (8,488 s
entre primera y última). La respuesta 01000474647b6d04 indica solicitud
rechazada, modo 0 y motivo 4. El token ya cambió. No es el motivo 3 de
expiración. La excepción del cliente ocurre al decodificar ese rechazo.
En 95517972 no se conserva qué condición falló. La carrera entre el reloj
al despertar y la lectura posterior de RX se reproduce en host, sin poder
atribuirle el episodio real. Ahora se lee el reloj después del snapshot
en dirección y tracción. No se amplían los límites de 120 ni 400 ms.

En la versión corregida consultar por Telnet de mantenimiento `pid.loss`
tras un corte. Guarda sólo la última pérdida de elegibilidad en RAM,
sin cambiar la trama UART. loss_ms es el tiempo desde arranque, age_ticks
la edad UART en ticks, mode el perfil anterior. flags suma los siguientes bits.
1 UART no fresca o sin autoridad Pi, 2 tracción deshabilitada, 4 estop,
8 freno solicitado, 16 velocidad solicitada cero, 32/64 límite izq/der,
128 salida no finita, 256 calibración, 512 ángulo/error inválido u otro,
1024 bloqueo RC, 2048 sensor inválido. Si UART no está fresca los campos
del comando pueden ser antiguos. Cero antes de la primera pérdida.
Una pausa por plan no cancela la sesión. Una pérdida de elegibilidad sí
requiere otra activación explícita. Nunca renovar con un token invalidado.

### AS5600 y recuperación en patrulla (v4, 2026-12-17)

ANGLE se lee desde 0x0E en una única petición de dos bytes. Se rechazan
palabras mayores a 4095 y saltos circulares de al menos 240 cuentas
(21,09 grados por muestra, umbral provisional para banco). No se enmascara
el nibble alto. El puente de dirección se detiene y el PID se reinicia ante
una muestra rechazada. Se requieren tres muestras válidas consecutivas para
retomar el PID. Un salto persistente respecto de la última referencia aceptada
puede dejar la dirección inhibida y dispara el bloqueo local descrito abajo.
Verificar en banco el comportamiento del sistema completo antes de
autorizar movimiento, incluidos los extremos, el arranque y la pérdida del bus.

Solo el perfil 5 conserva su sesión ante una única anomalía aislada de valor
con el resto de condiciones válidas. No hay pulsos durante la recuperación.
Se exige una renovación posterior a las tres muestras válidas, con secuencia
y token correctos y código distinto de 255. Se reinicia el detector de reposo.
El modo 5 por sí solo no acredita que se apliquen pulsos. No se modifica
la ventana de 400 ms. Una segunda anomalía en la sesión, fallo de transporte
(0xffff), parada, freno, pérdida de habilitación, UART caducada, límites o
bloqueo RC cancelan la sesión. No se abre otra automáticamente.

En pid.loss, raw es la palabra recibida en el evento del observador.
2048 indica muestra rechazada, 4096 espera de estabilización y 8192 OTA.
Los bits de seguridad se combinan. Se conserva el último evento incluso
si se reanuda. No cambia la trama UART. Emparejar el SHA de ocho dígitos en
la Jetson únicamente después del despliegue. Pruebas locales con
`bash tools/test_steering_observer.sh /ruta/salus_robot` y
`bash tools/tests/ota_guard_regression.sh`. Preparar sin transferencia con
`python3 tools/jetson_ota.py build`.

#### Bloqueo de tracción por dirección

La tarea de tracción consulta el estado local incluso sin sesión adaptativa.
Al inicializar los servos ordena freno completo. Exige tres lecturas válidas
antes de permitir tracción. Una primera muestra rechazada corta el acelerador
en la siguiente decisión de salida sin reducir la demanda de freno existente.
Tras tres muestras aceptadas y retorno a Ready antes de 120 ms, un segundo
rechazo aislado admite otra recuperación. A 30 ms por ciclo, cada pausa
nominal dura 90 ms. El puente de dirección permanece detenido mientras
la lectura es inválida o está en estabilización durante el control normal.
Un rechazo antes de recuperar Ready, tres rechazos en una ventana móvil
menor a 1000 ms entre primero y tercero, falta de recuperación en 120 ms
o un intervalo de 120 ms sin muestras tras la primera bloquean la tracción
y ordenan 100 % de freno. A los 1000 ms exactos expira el primer rechazo. La tarea de tracción evalúa el plazo independientemente
del PID. Los tiempos no incluyen planificación de la tarea ni respuesta del servo.

El diagnóstico pid.loss incluye interlock (0 arranque, 1 habilitable, 2 espera,
3 fallo de sensor, 4 muestras caducadas). Los estados 3 y 4 activan ESTOP y
FAILSAFE en la telemetría, con bit 16384 si el observador registra el bloqueo.
Son persistentes en RAM hasta reiniciar la placa. Ningún comando UART los
libera. Para recuperar, detener la misión, mantener parada remota, aislar la
tracción, corregir el fallo y reiniciar bajo supervisión con parada física
disponible. Verificar en banco dirección, freno y mando antes de rearmar.
El bloqueo no sobrevive a una pérdida de alimentación. No detecta un valor
fijo plausible ni sustituye protección física ante fallo de la tarea de
tracción o de los actuadores. No se añade tráfico UART.

Ver el [estudio de rearme supervisado](docs/AS5600_REARME.md).
Simulación local con `python3 tools/tests/steering_interlock_regression.py`.
Validar en banco desconexión, lectura anómala, inmovilización efectiva,
recuperación aislada, retención ante órdenes nuevas y arranque con sensor ausente.

#### Opción de pausa por muestra aislada en modo 5

Extensión optativa v4 de ObserveSet. Solo se acepta código 254 en una sesión
nueva de patrulla con secuencia 1 y token vigente. Arranca en pausa, sin
pulsos. La versión anterior rechaza este código. Mantener el emparejamiento
por revisión. Sin esta opción sigue vigente la política anterior para 0xffff.

Con 254, una muestra rechazada con el único indicador 2048 puede suspender
los pulsos sin perder la sesión. Se conserva el corte del acelerador y del
puente. Para compensar de nuevo se necesitan las tres muestras del filtro,
al menos 1000 ms desde la anomalía y una renovación activa válida posterior.
Las pausas 255 no reanudan. Una segunda falla dentro de 60 s o durante la
espera cancela la compensación. No cambia el bloqueo de tracción, que tiene
sus propios umbrales. El vencimiento UART de 400 ms sigue activo en pausa.

El contador de errores de lectura se consulta con pid.i2c. Se distinguen
fallos de escritura de registro, finalización de transmisión, respuesta corta,
byte ausente y palabra fuera de 12 bits. Incluye el autotest de arranque.
El valor raw de pid.loss por sí solo no permite distinguir estas causas.

### Modo continuo supervisado

El código 253 habilita la recuperación de sensor de 254 y permite distinguir
una parada normal. Solo se acepta para armar en modo 5 con secuencia 1.
Una consigna de velocidad cero aislada (máscara 16), antes del vencimiento,
con ángulo válido y sin pausa por sensor, termina la sesión con modo 0,
motivo 5 y token sucesor. No reanuda por sí sola. Un límite, bloqueo de
seguridad, pérdida de enlace o falla de sensor no son una parada normal.
La Jetson verifica el motivo, token y misión antes de autorizar otra sesión.
El plazo de 400 ms permanece activo incluso con ajuste 255.

El cliente puede enviar los 7 bytes de movimiento y los 26 de mantenimiento
juntos. Se validan por separado. La recepción no es atómica. Una respuesta
no renueva el permiso y el firmware no repite órdenes. Probar con
`bash tools/test_continuous_patrol.sh /ruta/salus_robot` sin abrir la UART.

### PI absoluto y detalle de captura · 18/12/2026

Extensión optativa de la versión 1. Se mantienen las longitudes de trama y los
límites de envío. El firmware deb5dc58 rechaza los selectores nuevos. No se
usa el opcode 8 para este nuevo guardado porque las versiones previas podrían
interpretarlo como una orden de guardar el candidato individual anterior.

| Opcode | Petición | Respuesta |
|---|---|---|
| 6 | selector 3, 4 o 5, Kp y Ki uint16 LE en centésimas, segundos uint8, ASCII PA | resultado de encolado en byte 0 |
| 5 | ASCII NV | perfil de arranque o última escritura verificada, formato de 5 con byte 7 igual a 0x4e |
| 3 | índice + 128, ASCII DT | ciclo uint16, inicio de ciclo en µs uint32, salida solicitada en centésimas de porcentaje int16, LE |

El selector 3 prueba Kp 5,40 a 10,00 y Ki 0 a 10,00 con Kd 0 y duración
1 a 60 s. No son límites de estabilidad demostrada. Se eligió el extremo
inferior de Kp de los ensayos actuales y margen sobre los 9 simulados.
Ki cero deja de acumular integral y no limpia el estado al cambiar el perfil.
Los selectores relativos conservan ±10 % y se comprueba el resultado absoluto
al aplicarlos. Se mantienen las condiciones de avance, la exclusión con el
observador, el latido y la reversión al perfil anterior.

El selector 4 exige duración cero y coincidencia exacta con el último ensayo
absoluto completado en esta sesión. No se admite un ensayo interrumpido por
pérdida de elegibilidad, reversión anticipada o falta de latido. Otro ensayo
invalida la selección. El 5 exige duración cero y 600,600 y permite recuperar
6/6/0 sin un ensayo previo. La escritura de profile_v1 se realiza fuera del
PID, con orden vigente de parada, freno 100 %, tracción deshabilitada,
consigna cero y velocidad Hall inferior a 0,025 m/s en valor absoluto.
Comprobar estado 0, perfil activo 5 y perfil NV tras guardar. El acuse inicial
no confirma escritura. La consulta NV utiliza la copia de RAM leída al
arrancar o verificada inmediatamente después de escribir. No implica otra
lectura flash. La calibración y el controlador de velocidad quedan separados.

El detalle se solicita tras la captura y reversión. Correlacionar por índice
y ciclo. Restar tiempos consecutivos módulo 2^32. No son tiempos UTC.
El valor −32768 indica dato inválido, incluido firmware sin detalle.
La salida se toma después de los límites y antes de cuantizar para el puente.
El PWM aplicado sigue en el registro 3 original. La memoria adicional para
marcas de tiempo y salida es de 768 bytes fijos. No hay tarea ni transmisión
periódica nueva. Con 128 muestras se necesitan 128 respuestas adicionales,
unos 32 s adicionales como mínimo al ritmo de diagnóstico. Confirmar en banco
carga, vencimientos, protección, persistencia tras reinicio y restauración.

### Extensión de diagnóstico 0xF3 · 21/12/2026

La recepción acepta 0xAA dentro de los datos y del CRC de una orden v2.
Tras error de versión o CRC busca un sufijo viable para recuperar sincronismo.
El bit 7 de estado en 0x55 indica máscara actual distinta de cero. Un cero
aislado no certifica que el emisor soporte diagnóstico.

La ESP32 envía como máximo una extensión cada 500 ms, después del control,
con TX libre, sin OTA ni respuesta de dirección pendiente. Son 43 bytes,
hasta 86 B/s extra (0,75 % de TX a 115200 8N1). La consulta desde ROS
no genera tráfico. Se difiere el detalle si el puerto está ocupado.

- Cabecera 0xF3 seguida de 21 bytes codificados en 42 símbolos. Por byte
  se transmite primero 0x60 OR nibble alto, después 0x60 OR nibble bajo.
- Cuerpo decodificado de 20 bytes little endian `<IIIIBBBB` y un CRC
  calculado como en v2 sobre esos 20 bytes sin cabecera ni codificación.
- Cuatro uint32 indican identificador aleatorio de arranque, millis de envío,
  secuencia del evento (0 sin evento) y millis del evento.
- Cuatro uint8 indican máscara actual, máscara anterior al evento, máscara
  posterior y contexto del evento. Bits 0–2 del contexto contienen Hall.
  El nibble alto se emite en cero tras retirar los bloqueos Hall persistentes.
  En registros previos indica 0 sin bloqueo, 1 Hall inválido, 2 pérdida de pulsos
  en marcha, 3 asistencia agotada o 4 asistencia interrumpida.
- Bits 0 a 7 de máscara en orden ascendente indican Hall indisponible,
  estado inválido, salto inválido, bloqueo de tracción, ángulo indisponible,
  retención o disparo del sensor de dirección, dirección vencida y ambos
  finales de carrera activos. Los incrementos de contadores de estado y salto
  inválidos mantienen su alerta un segundo desde la última detección.

Se muestrean cambios en la tarea TX. La RAM retiene 32 cambios de máscara.
Se alternan novedades y repetición del historial. Con enlace libre y sin
nuevos cambios una vuelta demora unos 16 s. Puede haber huecos por reinicio,
sobrescritura, cambios entre muestras o falta de capacidad de transmisión.
Instalar primero el receptor de salus_robot. Validar en banco antes de uso real.

### Muestreo pasivo de tracción 0xF4 · candidato de banco

Una trama de 99 bytes contiene 0xF4, 48 bytes de datos y CRC v2 sobre los
datos. Se codifican los 49 bytes posteriores a la cabecera en dos nibbles
por byte como en 0xF3. Orden little endian. El control 0x55 sale primero y
tienen prioridad las respuestas de dirección y 0xF3. Solo se agrega la
muestra con TX libre, sin OTA y con snapshots de Hall y tracción disponibles.
Periodo mínimo 125 ms con consigna, conmutación, pulsos recientes o incremento
de errores. En reposo se espacia a 2 s. Sin retransmisión ni confirmación.

| Offset | Contenido |
|---|---|
| 0, 4 | uint32 arranque y millis de muestreo TX |
| 8, 10 | uint16 secuencia y períodos Hall aceptados |
| 12, 14, 16, 18 | uint16 acumulados de repeticiones válidas de patrón 1–6, 000, 111 y saltos rechazados |
| 20 | Último rechazo, máscara anterior en bits 3–5 y nueva en 0–2 |
| 21, 23 | uint16 edad del rechazo en ms y último período válido en µs. 65535 indica saturación |
| 25, 27 | int16 consigna firmada tras límites y magnitud de rampa en mm/s |
| 29, 31 | int16 magnitudes medida y filtrada del lazo en cm/s |
| 33–38 | Dos pares P/I y D/base en décimas de punto porcentual, 12 bits con signo por valor, primer valor en los 12 bits bajos de cada grupo de 3 bytes |
| 39, 40, 41 | Duty LEDC ordenado 0–255, orden de freno en %, ángulo centrado int8 en grados |
| 42 | Bits 0–7 de inhibición, conmutación, relé REV, saturación, integral limitada, feedback aceptado, asistencia de arranque y asistencia de atasco |
| 43, 44 | Estado 0x55 y modo SpeedPidMode |
| 45, 46, 47 | Generación del contador Hall, edad de la muestra de control en ms limitada a 255, máscara Hall de TX |

El mínimo representable de los valores con signo indica dato no disponible.
Las magnitudes solo caracterizan el PID cuando ese controlador está activo.
El registro de la ISR conserva máscara y marca del último rechazo y contadores,
con 000 y 111 prioritarios sobre repetición. El contador de saltos incluye
secuencias inválidas y períodos inferiores a 500 µs. Un rechazo no renueva la
velocidad ni su vigencia. Tras un salto, el primer flanco válido sirve de
referencia y el siguiente mide el nuevo período. No cambia la trama.
Un salto puede corresponder al retorno desde un estado inválido. No atribuir un
fallo a un pin con esta evidencia. Interpretar el último rechazo solo con un
incremento reciente de contador. No se reconstruyen todos los flancos de una ráfaga.

A 115200 8N1, la extensión añade como máximo 792 B/s sostenidos en actividad,
49,5 B/s en reposo estable. Control y extensión juntos ocupan 9,29 ms de cable
en un ciclo de 10 ms. No se espera a que se vacíe TX. Validar margen en banco,
jitter, pila y descartes antes de integrar. El límite sostenido calculado con
0x55, 0xF3 y 0xF4 es 1678 B/s, 14,57 % de TX, sin mantenimiento ni otros logs.
Instalar primero el receptor y verificar el emparejamiento de revisión.
No cambia el PID, la política de tracción ni la calibración.

### Ensayo local de freno de trayectoria · UART v2

El prototipo ROS usa la combinación existente de tracción deshabilitada,
consigna cero, freno 100 y E-STOP inactivo para el freno transitorio por
margen de ruta. La placa no recibe el identificador de fuente ROS. La
protección adicional se aplica a cualquier trama de freno completo con
tracción deshabilitada. En esa condición se inhiben las anulaciones de
velocidad y PWM y se impide transferir autoridad a RC durante un corte
de UART. El corte conserva la espera de neutro, incluso si se detecta
por la separación entre dos tramas frescas. La espera por pérdida de
UART no acredita E-STOP para mantenimiento. El arranque y cualquier
E-STOP real siguen requiriendo neutro. La parada de emergencia tiene
prioridad y una orden de marcha no la borra.

Pruebas de PC en `tools/tests/full_brake.cpp` y
`tools/tests/uart_estop_latch.cpp`. Pendiente banco físico sin tracción
para validar la salida de freno, prioridades de RC, pérdida de UART y
reinicio antes de autorizar este uso del protocolo.

## Diagnóstico opcional de adquisición del AS5600 (0xF5, versión 1)

Prototipo de banco para #420 de salus_robot. Compilar con
`-DSALUS_AS5600_TRACE=1` solo para instrumentar. Por defecto vale 0 y se
excluyen los tiempos, contadores y envíos. No hay solicitud desde la Jetson.
El PID mantiene una lectura de ANGLE por vuelta. TX copia una vez el estado
publicado bajo el bloqueo existente y calcula el ángulo centrado de 0x55.

Se transmite como máximo una vez cada 110 ms, tras la primera lectura. Se
pospone si hay mantenimiento pendiente, OTA activa, TX ocupado o si ese
ciclo envía 0xF2, 0xF3 o 0xF4. Una sola escritura contiene 0x55 y después
0xF5. El nuevo registro de 77 bytes incluye la cabecera, 37 bytes de datos
y CRC de los datos. Cada byte posterior a la cabecera se transmite como
dos valores 0x60–0x6F, primero el nibble alto. Mismo CRC de 0xF3, polinomio
0x31 sin reflexión, inicial cero. El cuerpo sigue el formato little endian
`<BIHIQIIIIh` previo a la codificación.

| Offset | Tipo | Campo | Significado |
|---:|---|---|---|
| 0 | u8 | version | 1 |
| 1 | u32 | boot | Identificador de arranque compartido con 0xF3 |
| 5 | u16 | seq | Intentos de emisión 0xF5, desde 1 |
| 7 | u32 | tx | Número del ciclo 0x55 que acompaña al registro, desde 1 |
| 11 | u64 | end_us | Reloj monotónico de la ESP32 al volver de getAngle |
| 19 | u32 | age_us | Tiempo desde end_us al empezar a codificar 0xF5, 0xFFFFFFFF si queda fuera del rango |
| 23 | u32 | read_us | Tiempo dentro de getAngle, incluidas pausas de planificación |
| 27 | u32 | attempts | Lecturas terminadas, también rechazos y recuperación |
| 31 | u32 | faults | Resultados Fault de AngleGuard, incluidos saltos, excluido Settling |
| 35 | i16 | angle_cdeg | Copia exacta de 0x55 en centésimas de grado, −32768 si no disponible |

Los contadores se desbordan de forma modular. Un intento de emisión no
confirma recepción. El tiempo de preparación, la cola, el cable, la recepción
y la publicación quedan fuera de age_us. No restar relojes de equipos distintos.
La copia del ángulo permite usar el diagnóstico aun si se pierde su 0x55.

A 115200 8N1 se añaden hasta 700 B/s sostenidos, un 6,08 % de TX. El total
calculado con 0x55, 0xF3 y 0xF4 alcanza 2378 B/s, un 20,64 % sin mantenimiento
ni otros logs. Una emisión combinada de 85 bytes ocupa 7,38 ms nominales.
Instalar primero un receptor compatible. El receptor anterior puede sumar
descartes por los bytes desconocidos. Pendiente comprobar en banco tiempos,
pila, continuidad de control, RC, freno y protecciones antes de habilitarlo.

Esta rama estática de banco habilita la opción únicamente en esp32dev-ota-uart.

### Motivo de reversión en el banco AS5600

En esta imagen de diagnóstico, mientras el supervisor se encuentra en Trial,
se permite emitir el historial 0xF3 únicamente si la protección de dirección ya
quedó enclavada en StaleTrip o SensorTrip. El receptor distingue steering_stale
de steering_sensor_hold_or_trip. Un estado transitorio Holding no activa la
excepción. 0x55 se conserva delante, con prioridad de mantenimiento y TX libre.
0xF4 y 0xF5 permanecen inhibidos durante la prueba. No se otorga un pulso de
validación por la extensión y no se modifica la decisión de reversión.

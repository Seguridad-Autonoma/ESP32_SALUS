# Descifrado del PID de Aceleracion (`spid`)

Esta guia documenta como funciona el PID de aceleracion del proyecto. En este firmware, el "PID de aceleracion" es el **PID de velocidad** (`speed_pid`, comandos `spid.*`), no el PID de direccion (`pid.*`).

## Resumen rapido

- Modos de control: `NORMAL`, `OVERSPEED`, `STALL_ASSIST`, `STALL_LOCKOUT`, `FAILSAFE`.
- Salidas principales:
  - `throttlePercent` (acelerador).
  - `brakePercent` (freno automatico en overspeed).
- Pipeline del lazo:
  1. `targetRawMps` + clamp.
  2. rampa de setpoint (`targetRampedMps`).
  3. filtrado de velocidad medida.
  4. PID (con feedforward opcional).
  5. saturaciones + anti-windup.
  6. slew final de throttle y brake.

Referencias:
- `include/speed_pid.h`
- `src/speed_pid.cpp`
- `src/quad_functions.cpp`
- `src/ota_telnet.cpp`
- `src/main.cpp`

## 1) Entrada y clamps

En `speedPidCompute(...)`:

- `targetRawMps` se limita a `0..maxSpeedMps`.
- `measuredMps` se limita a `0..maxSpeedMps`.
- Si `dtSeconds` es invalido (`<=0`, `>1`, no finito), se usa `0.03 s`.

Objetivo: evitar NaN/infinito y proteger el lazo contra muestras anormales.

## 2) Rampa de setpoint

`targetRampedMps` sigue a `targetRawMps` con pendiente maxima:

- `maxSetpointRateMps2` (`spid.ramp`)

Comportamiento especial:

- Si la consigna cae a cero, `targetRampedMps` se pone en cero inmediato para evitar cola residual de acelerador.

## 3) Filtro de medicion

El lazo no usa la velocidad Hall raw directa para control fino. Hace:

1. Limitador de salto por pendiente maxima.
2. EMA corta (tau aprox. 45 ms).

Se mantiene telemetria de:

- `speedRaw` (raw)
- `speedFilt` (filtrada)

El control usa `measuredFilteredMps`.

## 4) Seleccion de modo (`NORMAL`/`OVERSPEED`/`STALL_ASSIST`/`STALL_LOCKOUT`/`FAILSAFE`)

### `FAILSAFE`

Entra cuando no hay feedback Hall valido y ya expiro la gracia de arranque.

Accion:

- throttle = 0
- brake = 0
- reset de terminos de control (P/I/D internos y estados auxiliares)

### `OVERSPEED`

En avance autónomo con Hall válido y reciente, pedido estable, rampa completa, sin freno residual ni asistencia de arranque por estancamiento, se retira potencia desde el primer ciclo de exceso. Se permite regulación continua desde NORMAL si la banda muerta del PI es positiva, el exceso no supera `spid.hys` y sigue estrictamente por debajo del umbral de freno. Con máximo 4,17 m/s y banda de freno del 3 %, ese umbral es 0,1251 m/s sobre la consigna. En RC, marcha atrás, cambios de consigna o al alcanzar el umbral de freno se mantiene la entrada inmediata al modo completo.

- Hasta 0,05 m/s de exceso y dentro de la banda muerta, se reduce la salida anterior a 40 puntos/s multiplicados por el exceso dividido por 0,05 m/s. Para excesos mayores dentro de la zona continua se usa toda la pendiente descendente. Se respeta todo pedido inferior del PI y el límite de pendiente.
- Después de calcular el mando del ciclo, se descarga la integral positiva en 0,5 puntos por punto de acelerador retirado tras limitar la pendiente, sin hacerla negativa. El diagnóstico PI refleja el estado actualizado. El mando previo a la rampa ya incluye la retirada y no se descuenta dos veces.
- Los dos intervalos comparten el temporizador de 240 ms. Con ciclos de 31 ms se activa OVERSPEED en la octava detección consecutiva. Un ciclo sin exceso reinicia la cuenta. En OVERSPEED se mantiene la retirada de potencia, el freno proporcional y la retención de modo hasta cumplir el tiempo configurado y volver a la consigna o por debajo.

En avance autónomo con Hall válido y reciente, sin freno y con consigna estable y rampa completa, se guarda el 50 % de la integral una sola vez al entrar en OVERSPEED desde NORMAL. Durante OVERSPEED el aporte I sigue en cero. Se descarta la memoria si se pierde alguna condición, se alcanza el umbral de freno o sigue habiendo exceso al vencer la retención de modo. Al volver a NORMAL el PI sigue integrando desde el valor conservado. Para la prueba 30/65 verificar ambos extremos tras la OTA y reponer en RAM el extremo superior si el reinicio recargó 55.

La gracia de inicio requiere una transición desde neutro. Un cambio de modo no concede una gracia nueva. Al perder realimentación después de esa gracia, la misma orden continua no permite reintentar el arranque desde FAILSAFE sin recuperar señal.

#### Perfiles experimentales del 21/12/2026

Se usa una imagen y los ajustes temporales existentes. Consultar `spid.status` en reposo, con tracción aislada y parada activa. Confirmar previamente Kp 10, Kd 0, rampa 2,8, base 30 a 55, bajada 45 y la calibración real. Los ajustes son globales, también afectan a RC y reversa. No ejecutar `spid.save` ni `spid.reset` durante la comparación.

| Perfil | Ki | Subida en puntos/s | Uso |
|---|---:|---:|---|
| A | 2 | 50 | Corrección de sobrevelocidad con calibración de campo |
| B | 2,25 | 50 | Aislar el cambio de integral |
| C | 2 | 60 | Aislar el cambio de arranque |
| D | 2,25 | 60 | Combinación tras comparar A, B y C |

Los comandos existentes `spid.ki` y `spid.thslewup` ajustan la RAM. Volver a los valores previos y verificar el estado al terminar. No extrapolar los tiempos del PWM a velocidad real. Conservar la referencia de A y medir arranque, exceso, recuperación, velocidad final y freno en condiciones comparables antes de persistir ninguna ganancia.

### `STALL_ASSIST` y `STALL_LOCKOUT`

Solo para arranque en avance sin giro previo observado, cuando el backend Hall está listo pero se agota la gracia sin transiciones, el firmware interpreta el caso como posible estancamiento bajo carga. No puede distinguirlo de un Hall desconectado.

- `STALL_ASSIST`: aplica un único impulso con `stallAssistThrottlePercent` durante `stallAssistWindowMs`, respetando el slew de throttle. Si vuelve una transición Hall, regresa a `NORMAL` inmediatamente.
- `STALL_LOCKOUT`: si vence el impulso sin Hall, corta throttle. Permanece mientras siga el pedido en el mismo ciclo de control. Se rearma en neutro o al reiniciar el PID.
- E-stop, freno, safety lock RC y conmutación de reversa tienen prioridad sobre el asistente.

### `NORMAL`

Se ejecuta el PID de velocidad con feedforward opcional y launch assist.

## 5) PID en modo normal

Error:

- `errorMps = targetRampedMps - measuredFilteredMps`
- banda muerta: `deadbandMps` (si `|error| < deadband`, error = 0)

Terminos:

- `P = kp * error`
- `D = -kd * d(measuredFiltered)/dt` (derivativo sobre medicion, filtrado por `derivativeFilterHz`)
- `I` con integracion condicionada y anti-windup

Anti-windup implementado:

- Si no satura empujando mas en la misma direccion, integra normal: `I += ki * error * dt`.
- Si satura y seguiria empujando a saturacion, descarga integral:
  - `I -= integratorUnwindGain * I * dt`
- Clamp final del integrador:
  - `I in [-integralLimit, +integralLimit]`

## 6) Feedforward/base throttle (`spid.ff.*`)

Si `throttleBaseEnable` esta activo y el target supera `throttleBaseActivationMinMps`, se calcula una base lineal:

- base a 0 m/s: `throttleBaseAtZeroMpsPercent`
- base a max speed: `throttleBaseAtMaxSpeedPercent`

Luego el PID trabaja como **delta** alrededor de esa base.

Limites del delta PID:

- arriba: `throttleBasePidDeltaUpMaxPercent`
- abajo: `throttleBasePidDeltaDownMaxPercent`

Comando pre-slew:

- con FF activo: `throttleCmdPreSlew = ffBase + ffDelta`
- sin FF: `throttleCmdPreSlew = pidSatOutput`

## 7) Launch assist (cuando FF no esta activo)

Para ayudar arranques desde baja velocidad:

- ventana temporal: `launchAssistWindowMs`
- piso de throttle: `minThrottlePercent`
- solo hasta velocidad: `minThrottleAssistMaxSpeedMps`

Ademas:

- `feedbackLaunchGraceMs` permite tolerar falta temporal de transiciones Hall durante arranque sin cortar inmediatamente.

## 8) Slew final de actuadores

Throttle:

- subida max: `throttleSlewUpPctPerSec`
- bajada max: `throttleSlewDownPctPerSec`

Brake automatico de overspeed:

- subida max: `overspeedBrakeSlewUpPctPerSec`
- bajada max: `overspeedBrakeSlewDownPctPerSec`

Interaccion freno-throttle:

- si freno aplicado supera umbral interno, se inhibe throttle.

## Parametros `spid.*` y efecto de cada uno

Defaults actuales definidos en `src/main.cpp` (pueden ser sobreescritos por NVS si hubo `spid.save`).

### Ganancias PID

- `spid.kp` -> `kp` (default `10.0`): respuesta proporcional.
- `spid.ki` -> `ki` (default `2.0`): elimina error estacionario.
- `spid.kd` -> `kd` (default `0.0`): amortiguacion por derivada de medicion.

### Setpoint y limites base

- `spid.max` -> `maxSpeedMps` (default `4.17`): clamp superior de setpoints y medicion para el lazo.
- `spid.ramp` -> `maxSetpointRateMps2` (default `2.0`): pendiente maxima del target rampado.
- sin comando telnet directo:
  - `integralLimit` (default `100.0`)
  - `deadbandMps` (default `0.05`)

### Asistencia de arranque y slew de throttle

- `spid.minthrottle` -> `minThrottlePercent` (default `90`)
- `spid.thslewup` -> `throttleSlewUpPctPerSec` (default `30`)
- `spid.thslewdown` -> `throttleSlewDownPctPerSec` (default `45`)
- `spid.minth.spd` -> `minThrottleAssistMaxSpeedMps` (default `0.35`)
- `spid.launchwin` -> `launchAssistWindowMs` (default `1200`)

### Feedforward (base + delta PID)

- `spid.ff on|off` -> `throttleBaseEnable` (default `true`)
- `spid.ff.base0` -> `throttleBaseAtZeroMpsPercent` (default `0`)
- `spid.ff.basemax` -> `throttleBaseAtMaxSpeedPercent` (default `55`)
- `spid.ff.du` -> `throttleBasePidDeltaUpMaxPercent` (default `100`; permite que el PID alcance el límite absoluto de throttle)
- `spid.ff.dd` -> `throttleBasePidDeltaDownMaxPercent` (default `45`)
- `spid.ff.minspd` -> `throttleBaseActivationMinMps` (default `0.10`)
- `spid.ff.grace` -> `feedbackLaunchGraceMs` (default `1200`)

### Recuperación por estancamiento Hall

- `spid.stall.throttle` -> `stallAssistThrottlePercent` (default `90`)
- `spid.stall.window` -> `stallAssistWindowMs` (default `1200`)
- Los cambios son runtime; `spid.save` los persiste. La migración NVS v4 -> v5 conserva el resto de tunings y eleva `spid.ff.du` a `100`.

### Robustez de integrador y derivativo

- `spid.iunwind` -> `integratorUnwindGain` (default `0.35`)
- `spid.dfilter` -> `derivativeFilterHz` (default `3.0`)

### Overspeed / auto-brake

- `spid.brakecap` -> `overspeedBrakeMaxPercent` (default `30`)
- `spid.hys` -> `overspeedReleaseHysteresisMps` (nombre NVS histórico, ahora limita el margen de confirmación, cero lo desactiva)
- `spid.brakeslewup` -> `overspeedBrakeSlewUpPctPerSec` (default `35`)
- `spid.brakeslewdown` -> `overspeedBrakeSlewDownPctPerSec` (default `55`)
- `spid.brakehold` -> `overspeedBrakeHoldMs` (default `200`)
- `spid.brakedb` -> `overspeedBrakeDeadbandPercent` (default `3`)

## Como observar todo esto en vivo

Comandos utiles por Telnet:

```text
spid.status
spid.stream on 200
drive.log pid on 100
```

Campos de `spid.status` para tuning:

- `targetRaw`, `target`, `speedRaw`, `speedFilt`, `err`
- `p`, `i`, `d`, `unsat`, `sat`
- `ffBase`, `ffDelta`, `ffPre`, `ffAct`
- `throttle`, `throttleRaw`, `throttleFilt`
- `brake`, `brakeRaw`, `brakeFilt`
- `sat`, `iclamp`, `launch`, `stall`, `stallLock`, `stallMs`, `hold`, `mode`, `failsafe`, `overspeed`

## Escenarios de validacion sugeridos

1. Reposo
- Comando: `spid.status`
- Esperado: `target=0`, `throttle=0`, modo `NORMAL` o `FAILSAFE` segun feedback.

2. Escalon de consigna
- Comando: `spid.target 1.5`
- Esperado: `targetRaw` sube inmediato, `target` sube con rampa (`spid.ramp`).

3. Saturacion + anti-windup
- Consigna alta sostenida.
- Esperado: `sat=Y` y/o `iclamp=Y`; observar efecto de `spid.iunwind`.

4. Feedforward ON/OFF
- Comandos: `spid.ff on`, luego `spid.ff off`.
- Esperado: con ON aparecen `ffBase/ffDelta`; con OFF `ffBase` tiende a 0.

5. Overspeed
- Forzar `speed > target`.
- Comprobar caída inmediata del acelerador, confirmación de excesos pequeños y salida de OVERSPEED únicamente tras la retención y sin exceso. El freno puede quedar en cero dentro de su banda muerta.

6. Recuperación Hall estancado
- Con consigna de avance, mantener Hall sin transiciones por más de las gracias de feedback.
- Esperado: `mode=STALL_ASSIST` durante la ventana configurada y luego `mode=STALL_LOCKOUT`, `throttle=0`, `failsafe=Y`.
- Al devolver Hall durante `STALL_ASSIST`, esperado: retorno a `NORMAL`. Tras `STALL_LOCKOUT`, soltar el mando y verificar la señal antes de reemitir la consigna.

## Limitación de patinaje

Los tres Hall miden velocidad de motor/transmisión. Una rueda que patina puede dejar al controlador con RPM normal o alta aunque el robot no avance; el firmware no puede detectarlo ni garantizar desplazamiento real. Para diagnosticar diferencia entre ruedas se requieren encoders independientes por rueda. Para medir avance sobre suelo aun con patinaje, hace falta una referencia externa como IMU fusionada con GNSS, visión/LiDAR odometry o flujo óptico.

## Supuestos de esta guia

- Se documenta el comportamiento actual del branch local.
- La fuente de verdad tecnica es el codigo (`speed_pid.cpp`, `main.cpp`, `ota_telnet.cpp`).
- No hay cambios de API publica en esta implementacion de documentacion.

### Límites para validar en banco · 21/12/2026

Sin consigna activa se borra la cola del acelerador. En marcha con demanda,
el PID corta por pérdida de realimentación al vencer su plazo de gracia.
Un Hall que mantiene un patrón plausible desde el arranque puede seguir
pareciendo reposo. La ausencia de flancos tampoco demuestra que el chasis
se detuvo. Comprobar arranque lento, inversiones, inercia, pérdida de señal,
cambio RC/UART, freno y parada de emergencia antes de autorizar uso físico.
No se recalibraron ganancias, rampa ni curva PWM.

### Lecturas Hall intermitentes en marcha · 21/12/2026

La ISR descarta estados y saltos inválidos al calcular el período. Sus
contadores alimentan el diagnóstico aunque el control pueda seguir operando.
Si la tarea de tracción muestrea 000 o 111 en marcha ya establecida, admite
el período válido anterior hasta 100 ms desde la última transición aceptada,
dentro del límite normal de frescura. El plazo es provisional para banco.
La anomalía no ordena frenar. La consigna de acelerador puede disminuir
pero no aumentar hasta recibir otra transición válida con patrón correcto.
La vuelta a neutro o salida del control de velocidad termina esa retención.

La tolerancia requiere driver operativo, velocidad finita, giro observado
y transiciones previas de la fuente activa. No habilita arranque desde cero,
PWM de banco ni conmutación de relé. Mantiene las prioridades de freno,
parada, dirección y seguridad. Con patrón inválido fuera de la ventana y
demanda activa se inhibe la salida. Al volver una lectura válida puede
recuperarse con la orden todavía activa. Soltar el mando antes de intervenir.
### Registro de excesos en RAM

En mantenimiento usar `spid.trace 0` por Telnet para el último evento y edades 1 a 7 para los anteriores. Cada consulta devuelve un evento con ID, tiempo desde arranque en ms y hasta 12 ciclos terminando en la transición. Columnas dt (s), consigna de rampa, Hall crudo y filtrado (m/s), acelerador en %, integral en puntos y tiempo consecutivo de exceso en regulación continua (s). El temporizador vuelve a cero al salir de la zona continua. La consulta no borra eventos. La rodadura en neutro no abre nuevos episodios de sobrevelocidad. El reinicio de placa sí. Sin escrituras NVS ni tráfico UART adicional.

- recovered indica retorno a consigna tras regulación continua. interrupted indica interrupción.
- persistent indica entrada por duración. limit indica exceso superior a 0,05 m/s. ineligible agrupa las demás condiciones de entrada inmediata.

Validación pendiente en banco y en campo con 30/65 y PID 10/2/0. Contrastar con GNSS los excesos, las caídas y los pedidos de freno. Verificar la respuesta en descensos y con cambios de consigna.

### Reversión de bloqueos Hall · 21/12/2026

Se retiran los enclavamientos añadidos por Hall, la retención de freno por
inversión detectada y la compensación de pendiente. No se requiere parada
remota para rearmar un error Hall pasajero. En marcha se usa la gracia
original del PID (1 s desde que faltan flancos nuevos). Con período vencido
se limita la orden al esfuerzo previo y no se inicia asistencia de arranque
tras haber visto movimiento. El relé conserva un segundo sin cambios de
estado en ambos sentidos. Solo las repeticiones de la misma máscara válida
dejan de reiniciar el plazo. No hay retención automática en pendiente.

### Muestreo Hall

La ISR lee los tres Hall desde una única muestra de GPIO.in. Una repetición
sigue registrada y no se acepta como avance. Medir el origen de las repeticiones
con tracción físicamente aislada antes de concluir que son interferencia.

## Observador Hall de seis intervalos

El PID conserva su medición de un período y filtro de 45 ms. Después de cada
cálculo exitoso del PID, se registra otra estimación sobre la misma captura.
La ISR guarda siete tiempos en RAM. La tarea de control toma hasta seis
intervalos consecutivos de un mismo sentido que entren en 40 ms. Si el último
supera ese plazo, usa solo ese intervalo. Divide la distancia total por el
tiempo transcurrido. El filtro paralelo usa la misma limitación de 20 m/s²
y constante de 35 ms. La lectura cruda alternativa se registra sin recorte,
el filtro limita su entrada al máximo configurado.

Un salto, una repetición, 000/111, una inversión, un intervalo nulo, el
vencimiento de señal o el reinicio de estadísticas invalidan la ventana.
El filtro se inicializa con la primera estimación válida de la nueva secuencia.
Con menos de dos marcas válidas se informa n=0 y nan en ambas columnas nuevas.
Excluir estos casos de la comparación y medir su frecuencia por separado.
El observador no escribe en NVS ni publica por UART.

Por Telnet, `spid.obs` devuelve la última muestra. `spid.obs N` lee desde
el número de secuencia N inclusive, hasta 12 filas por consulta. La respuesta
termina con `[OBS] next=N end=M`. Continuar desde next. Si next coincide con
end, esperar muestras nuevas. Si aparece unavailable, la secuencia solicitada
no está disponible. Marcar la discontinuidad y retomar desde el cursor devuelto.
Se guardan 128 muestras en RAM (~4 s a 31 ms). Para una pasada completa leer
cada 250 ms desde otro equipo y conservar los números de secuencia. Sin PID
activo la última muestra puede ser antigua. Comprobar ms y secuencia.

```text
[OBS] seq,ms,consigna,sentido,modo,cruda_PI,filtrada_PI,cruda_obs,filtrada_obs,n,ventana_us
```

Tiempo desde arranque en ms. Consigna firmada y magnitudes de velocidad en m/s.
Sentido Hall +1 avance, -1 reversa, 0 desconocido. Modo numérico del PI activo.
La consulta no dispara movimiento ni cambia el control. Para validación en
placa comprobar pila y tiempos de ciclo, RC, failsafe y continuidad de UART.
Comparar con GPS sincronizado en recta, desaceleración, giro y reversa antes
de considerar cualquier cambio en la realimentación.

[Resultados de regulación continua y calibración de campo del 26/12/2026](docs/REGULACION_CONTINUA_2026-12-26.md)

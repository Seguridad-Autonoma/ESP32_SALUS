# Comandos OTA y Logs WiFi (`ESP32_SALUS`)


## Desde la computadora por SSH a la Jetson sin perder Internet

Ejecutar desde la raíz de `ESP32_SALUS`. Se necesita Python 3, el alias SSH
`jetson` con clave y permiso sudo en la Jetson. El script pide la contraseña
de sudo por terminal y lee la clave del AP de `platformio.ini`. Los datos
viajan por la entrada estándar de SSH. No pegar claves en comandos ni logs.

## Actualización normal con WiFi bajo demanda

En el perfil UART de producción usar `update`. El modo histórico `flash`
compila otro perfil con radio permanente. `trial-60` e `install-uart` se
reservan a la migración inicial con sus imágenes fijas.

Mantener el robot inmovilizado, sin misión, tracción físicamente aislada,
parada remota activa, E-stop accesible y alimentación estable. Verificar
la recuperación antes de instalar. El ejemplo toma 2324159a como origen.
Sustituirlo por la revisión real que entrega la operación UART 11.

```bash
git fetch origin main
python3 tools/jetson_ota.py build-uart
python3 tools/jetson_ota.py update --current 2324159a
```

Ambos comandos compilan `esp32dev-ota-uart` desde un árbol limpio que
incluye main y el soporte de OTA por UART. Admiten `--project RUTA` para
otro worktree de firmware y `--sha256 HASH` para exigir los mismos bytes que
en el ensayo. Conservar el binario validado y su hash fuera de .pio.
La comprobación del bootloader y la tabla compara los archivos compilados.
No lee la flash física.

En la Jetson se requiere el controlador con `SALUS_OTA_FIRMWARE_REVISION=managed`.
Al habilitar este modo por primera vez registrar la revisión validada en
`/ros2_ws/state/control/ota-revisions` dentro del contenedor, ocho dígitos
hexadecimales en minúscula y LF. En cada instalación el cliente comprueba la
revisión, el AP apagado, la parada persistente, el freno, la velocidad y la
ausencia de misión. Escribe atómicamente el par origen y destino en el
estado persistente para que ambas versiones mantengan acceso a la radio.
El servicio conserva la propiedad exclusiva de UART.

La Jetson abre el AP, autentica OTA, vuelve a verificar el reposo y envía
una sola imagen. Tras el reinicio comprueba la revisión nueva, abre el AP
por UART, autentica sin transferir otra imagen y ordena el cierre. El
supervisor confirma la imagen tras cinco segundos de salud continua. El
límite de 60 s solo opera mientras la imagen sigue pendiente. Si falla
esta validación, el supervisor intenta volver a la imagen previa.
Una vez confirmada, los reinicios ordinarios no activan ese retorno.

Ante un error comprobar qué firmware responde y si sigue pendiente.
Un fallo del cliente después de confirmar no implica reversión. No repetir
una transferencia a ciegas. Confirmar AP apagado, UART, freno y tracción
antes de habilitar movimiento. Se preservan los controles de mantenimiento
y recuperación de la guía de campo.

### Conectarse durante 60 segundos

```bash
python3 tools/jetson_ota.py connect
```

Esperar el mensaje de conexión disponible. En otra terminal, comprobar desde
la Jetson las dos rutas, la comunicación y la salida HTTPS.

```bash
ssh jetson
ip route get 192.168.4.1
ip route get 1.1.1.1
ping -c 3 192.168.4.1
curl -fsS -o /dev/null -w '%{http_code} %{local_ip}\n' https://example.com
```

- La Jetson debe tener Ethernet `enP8p1s0` como salida a Internet y Wi-Fi
  `wlP1p1s0` libre. La ESP32 debe estar anunciando su AP de rescate
  `esp32-salus`. Si ya está conectada a otra red, el AP puede no estar disponible.
- El perfil temporal usa DHCP solo para la red local de la ESP32. Ignora rutas
  y DNS automáticos, excluye la ruta por defecto, desactiva IPv6 en ese perfil
  y evita la reconexión automática. La ruta a `192.168.4.1` debe ser directa por
  Wi-Fi. El tráfico a `1.1.1.1` debe seguir por Ethernet.
- Antes de activar el perfil, systemd programa su eliminación en la Jetson.
  Los 60 segundos cuentan desde ese momento, incluso si se corta SSH.
  Si hace falta terminar antes, identificar el perfil de esta ejecución en
  `nmcli con show --active` y usar `sudo nmcli con delete NOMBRE_DEL_PERFIL`.
  Comprobar con `nmcli device status` que el Wi-Fi quedó desconectado.
- Evitar sesiones Telnet simultáneas. Un nuevo cliente desplaza al anterior
  y la consola permite actuar sobre el robot.

### Consultar ArduinoOTA sin enviar firmware

```bash
python3 tools/jetson_ota.py probe
```

Es el modo predeterminado. Envía una invitación UDP de tamaño cero a
`192.168.4.1:3232`, espera un desafío AUTH y envía un comando inválido para
salir de WAITAUTH. No responde al desafío ni abre un servidor TCP. Elimina
el perfil al terminar, con el mismo límite de 60 segundos. Si hay timeout,
revisar la red antes de repetir. No ejecutar durante otra actualización.

El 17/12/2026 la Jetson obtuvo `192.168.4.2`, se recibió AUTH en dos pruebas
y HTTPS siguió disponible antes, durante y después.

### Validar una credencial configurada sin transferir firmware

`python3 tools/jetson_ota.py auth` responde una sola vez al desafío con la
clave configurada. Envía sólo UDP con puerto de transferencia y tamaño cero.
ArduinoOTA 2.0.17 devuelve OK antes de Update.begin, que rechaza tamaño
cero antes de seleccionar partición. Es esperable OTA_BEGIN_ERROR. No abrir
una carga simultánea. El cliente no abre un servidor TCP y vuelve a consultar
AUTH para comprobar la disponibilidad. No usar con otras implementaciones
sin revisar su manejo del tamaño cero.

El 17/12/2026 la ESP32 aceptó la credencial y volvió a responder AUTH tras
la prueba. El perfil temporal fue eliminado. No se probó escritura, reinicio
ni recuperación física.

### Flasheo histórico con AP permanente, solo durante mantenimiento autorizado

Para el robot con WiFi bajo demanda usar [update](#actualización-normal-con-wifi-bajo-demanda).

Leer primero la sección de recuperación al final. Mantener parada remota UART activa,
tracción deshabilitada y velocidad solicitada cero durante el nuevo arranque.
Inmovilizar el robot, aislar la tracción, tener el E-stop accesible y asegurar
alimentación estable y recuperación por cable. El callback OTA no inhibe los
actuadores. Actualizar la referencia con `git fetch origin main` y revisar
`git diff origin/main...HEAD`. Se exige árbol limpio y que HEAD incluya
origin/main local. La herramienta no consulta GitHub por sí sola.
Para compilar sin SSH, red del robot ni escritura en placa, usar
`python3 tools/jetson_ota.py build`. Registrar commit y SHA-256.
El pedido explícito autoriza la carga y el reinicio sin otra confirmación.
El modo `flash` recompila y continúa directamente. Revisar compatibilidad de particiones y protocolo
UART. Ejecutar únicamente si se quiere escribir y reiniciar la placa.

```bash
python3 tools/jetson_ota.py flash
```

Requiere `pio` local. Compila `esp32dev-ota-ap`, muestra SHA-256. Se mantiene la
autenticación sudo de la Jetson. Envía el binario y el espota.py del framework por
SSH. En la Jetson verifica el hash, consulta AUTH y usa espota con retorno
TCP al puerto 3233 de la IP Wi-Fi. El temporizador de respaldo es de 600 s
en este modo. No cortar SSH ni la alimentación. Ante un error comprobar el
estado de la placa antes de reintentar. El éxito de espota no confirma el
arranque. Antes de habilitar movimiento verificar versión, telemetría UART,
RC, failsafe, frenos y dirección en condiciones de banco.
Nota operacional: la UI web local fue removida. Las herramientas host soportadas son CLI Telnet y scripts HIL en `tools/tests`.

## Requisito rapido

Ejecutar desde la carpeta del proyecto:

```bash
cd /home/leosole/Desktop/SALUS/ESP32_SALUS
```

Si `pio` no esta en `PATH`, usar:

```bash
~/.platformio/penv/bin/pio
```

## Upload por cable (USB)

```bash
pio run -e esp32dev -t upload --upload-port /dev/ttyUSB0
```

## Upload OTA por STA

```bash
pio run -e esp32dev-ota-sta -t upload
```

Objetivo OTA STA por defecto:

- Hostname: `esp32-salus.local`
- Puerto OTA: `3232`

## Upload OTA por AP (fallback)

Primero conectarse al AP de la ESP32:

```bash
nmcli --ask dev wifi connect "esp32-salus"
```

Luego subir por OTA AP:

```bash
pio run -e esp32dev-ota-ap -t upload
```

Objetivo OTA AP por defecto:

- IP: `192.168.4.1`
- Puerto OTA: `3232`

## Ver logs por WiFi (Telnet)

### En modo STA

```bash
telnet esp32-salus.local 23
```

Alternativa:

```bash
nc esp32-salus.local 23
```

### En modo AP

```bash
telnet 192.168.4.1 23
```

Alternativa:

```bash
nc 192.168.4.1 23
```

## Comandos utiles dentro de Telnet

```text
net.status
pid.status
spid.status
steer.status
comms.status
comms.halltrace
speed.status
speed.reset
speed.stream
speed.uart
pid.stream
spid.stream
spid.target
drive.log
drive.pwm
drive.dir
rc.raw
drive.rc.status
drive.rc.stream
drive.rc.cal
sys.rt
sys.stack
sys.jitter
sys.reset
exit
```

Notas de sesion:
- Solo se mantiene un cliente Telnet a la vez.
- Si entra un cliente nuevo, reemplaza al anterior automaticamente.
- Una sesion inactiva se cierra sola (timeout) para evitar bloqueos por clientes colgados.
- `exit` (alias: `quit`, `logout`) cierra la sesion actual inmediatamente.

## Velocidad Hall (`speed.*`)

Backend activo por ISR Hall en `GPIO26/27/14` (active-low), con dirección por secuencia Hall.

- `speed.status`: muestra snapshot Hall con signo (`dir=FWD/REV/UNK`, `km/h`, `m/s`, `rpm`, `speedAbs`) y contadores.
- `speed.reset`: reinicia contadores Hall y devuelve estado actualizado.
- `speed.stream on [ms] | speed.stream off`: stream periódico de `speed.status` (rango `20..5000 ms`).
- `speed.uart`: responde `N/A source=hall` (sin backend UART de velocidad).
- En `stale` (sin transiciones frescas), `speed=0` y `dir=UNK`.
- La telemetría UART a Pi sigue enviando magnitud (`speed_meas_u16` absoluto) en esta fase.

## Trace diagnóstico Hall/UART (`comms.halltrace`)

- `comms.halltrace` muestra si está activo.
- `comms.halltrace` o `comms.halltrace status` muestra el stream live, estado de la captura RAM autónoma, cantidad de muestras, trigger, `logQ` y `logDrop`.
- `comms.halltrace on | comms.halltrace off` habilita/deshabilita una línea de texto por cada TX UART `0x55`, con `seq`, `txUs`, `speedCenti`, `periodUs`, `lastTransitionUs`, `eventAgeUs`, estado Hall y contadores ISR/validación.
- `comms.halltrace arm | clear` rearma o borra la captura circular autónoma; `comms.halltrace dump [start] [count<=64]` la descarga por páginas después de que se congela.
- El stream live se apaga automáticamente al cerrar Telnet. La captura RAM sigue funcionando sin Telnet y se congela tras un trigger diagnóstico de 10,00 m/s, conservando contexto previo y 50 muestras posteriores.
- Ambos mecanismos son sideband sólo para correlación; no cambian la trama binaria, el control ni el filtrado Hall. La captura se pierde si la ESP32 se reinicia o queda sin alimentación.
- Procedimiento y semántica de los campos: [HALL_OBSERVABILITY.md](HALL_OBSERVABILITY.md).

## Diagnóstico de sistema (`sys.*`)

- `sys.rt`: snapshot de runtime por tarea instrumentada (`loopUs`, `maxLoopUs`, `jitter`, `overrun`, `notifyTimeout`, `core`, `prio`).
- `sys.stack`: high-water mark de stack por tarea instrumentada (palabras y bytes).
- `sys.jitter`: estado del stream de jitter.
- `sys.jitter on [ms] | sys.jitter off`: habilita/deshabilita stream periódico de resumen de jitter (`50..5000 ms`).
- `sys.reset [keep|full]`: resetea acumulados de diagnóstico (`keep` por defecto preserva registro de tareas).

## PID de velocidad (`spid.*`)

- Guia tecnica detallada del lazo y tuning: [SPID_ACCEL_PID.md](SPID_ACCEL_PID.md).
- `spid.status`: muestra snapshot runtime del PID de velocidad (`target raw/ramped`, `speed`, `error`, `p/i/d`, `unsat/sat`, feedforward `ffBase/ffDelta/ffPre`, `mode`, `overspeed`, `throttle`, `brake`, `brakeRaw`, `brakeFilt`, `hold`, `failsafe`) y configuración (incluye `ff{en,b0,bmax,du,dd,min}` y `flgr`).
- `spid.set <kp> <ki> <kd>`: actualiza ganancias.
- `spid.kp <v> | spid.ki <v> | spid.kd <v>`: ajusta cada ganancia en vivo.
- `spid.ramp <mps2>`: ajusta rampa máxima de setpoint en `m/s^2`.
- `spid.minthrottle <pct>`: piso mínimo de throttle del speed PID en seguimiento (`0..100`, default `90`).
- `spid.thslewup <pctps>`: slew de subida del throttle final (`%/s`, default `30`).
- `spid.thslewdown <pctps>`: slew de bajada del throttle final (`%/s`, default `45`).
- `spid.minth.spd <mps>`: velocidad máxima para aplicar asistencia de arranque con `minthrottle` (default `0.35`).
- `spid.launchwin <ms>`: ventana temporal de asistencia de arranque (default `1200`).
- `spid.ff on|off`: habilita/deshabilita feedforward de throttle base + PID delta.
- `spid.ff.base0 <pct>`: throttle base a `0 m/s` para el mapeo lineal feedforward (default `0`).
- `spid.ff.basemax <pct>`: throttle base a `max_speed_mps` (default `55`).
- `spid.ff.du <pct>`: delta máximo positivo del PID sobre el base (default `35`).
- `spid.ff.dd <pct>`: delta máximo negativo del PID bajo el base (default `45`).
- `spid.ff.minspd <mps>`: velocidad mínima para activar feedforward (default `0.10`).
- `spid.ff.grace <ms>`: tolerancia extra de feedback Hall durante arranque (`feedbackLaunchGraceMs`, default `1200`).
- `spid.iunwind <gain>`: descarga del integrador en saturación (`anti-windup`, default `0.35`).
- `spid.dfilter <hz>`: filtro del derivativo sobre medición Hall (default `3.0`).
- `spid.max <mps>`: ajusta velocidad máxima usada para clamp de setpoints remotos/RC (default `4.17`, equivalente a `15 km/h`).
- `spid.maxrev <mps>`: ajusta clamp máximo de magnitud en reversa (default `1.30`).
- `spid.awx <scale>`: ajusta multiplicador de anti-windup en reversa clamped (default `2.5`).
- `spid.brakecap <pct>`: tope de freno automático por overspeed (`0..100`, default `30`).
- `spid.hys <mps>`: límite adicional del exceso menor en avance Pi (valor histórico 0,3, tope efectivo 0,05 m/s, cero desactiva la confirmación).
- `spid.brakeslewup <pctps>`: limita subida del freno automático (`%/s`, default `35`).
- `spid.brakeslewdown <pctps>`: limita bajada del freno automático (`%/s`, default `55`).
- `spid.brakehold <ms>`: tiempo mínimo en overspeed antes de liberar (`ms`, default `200`).
- `spid.brakedb <pct>`: banda muerta del freno automático (no mueve servo por debajo de este valor, default `3`).
- `spid.target <mps|off>`: override de setpoint de velocidad firmado por Telnet para pruebas HIL (`+` limitado por `spid.max`, `-` limitado por `rev.max` default `1.35 m/s`). `off` devuelve el control a PI/RC.
- `rc.raw`: diagnóstico del receptor PPM en GPIO16. Muestra estado RMT (`rmt`), bursts crudos (`rawBursts`), frames decodificados (`decoded`), fallos (`fail`), recuperaciones RMT (`rst=ok/err`, `rstErr`), edad del ultimo burst (`rawAgeMs`) y muestras `level:duration`. En operacion normal `rawBursts` y `decoded` deben subir continuamente, `fail` debe quedar en cero o muy bajo, y `rawAgeMs` debe mantenerse bajo. Si `rawBursts` se clava y `rst` sube, el watchdog esta recuperando el RMT; si `rstErr` es distinto de cero, revisar el error del driver.
- `drive.rc.status`: snapshot del camino RC hacia `speed_pid` (`raw/filt/norm`, `aux5`, `fresh`, `elig`, `revReq`, `latched`, estado de auto-calibración neutral y `targetRaw/targetShaped`).
- `drive.rc.stream on [ms] | drive.rc.stream off`: stream periódico de `drive.rc.status` (`50..1000 ms`, default `100 ms`).
- `drive.rc.cal on|off`: habilita o congela la auto-calibración del offset neutral del filtro RC.
- `drive.pwm <0..100> | drive.pwm off`: override directo de PWM para pruebas de banco.
- `drive.dir`: muestra estado de dirección del relé (`FWD/REV`, switching, relay, pin, activeLow).
- `drive.dir fwd|rev`: solicita cambio de dirección (solo disponible con `drive.pwm` activo).
- `hazard.status`: informa `[HAZARD] Deshabilitado/no inicializado; sin control de GPIO` en la configuración actual.
- `hazard.on | hazard.off | hazard.auto`: conservados, pero responden lo mismo sin actuar sobre GPIO. `hazard.help` lista comandos e informa el estado.
- La baliza está deshabilitada (`HAZARD_ENABLED=false`); no se inicializa ni se crea su tarea. GPIO32 pertenece exclusivamente a FWD/REV.
- `spid.save`: persiste configuración en NVS (`speed_pid`, incluyendo `thsup`, `thsdown`, `minspd`, `lwin`, `ffen`, `ffb0`, `ffbmx`, `ffdu`, `ffdd`, `ffmin`, `flgr`, `iunw`, `dfhz`, `brkcap`, `hys`, `brsu`, `brsd`, `brhms`, `brdb`).
- NVS `speed_pid` versión actual: `ver=4` (migración automática desde `ver=3` preservando tunings y aplicando defaults nuevos).
- `spid.reset`: restaura defaults y persiste en NVS.
- `spid.stream on [ms] | spid.stream off`: stream periódico de `spid.status` para tuning en vivo (`50..5000 ms`).

## PID de direccion (`pid.*`)

- `pid.status`: muestra ganancias y modificadores (`deadband`, `minActive`) del PID de giro.
- `pid.set <kp> <ki> <kd>`: actualiza ganancias de giro.
- `pid.kp <v> | pid.ki <v> | pid.kd <v>`: ajusta cada ganancia en vivo.
- `pid.deadband <pct>`: banda muerta aplicada sobre salida PID.
- `pid.minactive <pct>`: salida minima activa (default `0` para evitar oscilacion en centro).
- `pid.stream on [ms] | pid.stream off`: stream runtime para debug (`src`, `cmd`, `sensorDeg`, `targetDeg`, `errDeg`, `out`, `dt`, limites).

## Logs de drive (`drive.log`)

- `drive.log`: muestra estado actual de logs `[DRIVE]` base y del trace forense PID (`base=ON/OFF pid=ON/OFF period=<ms>`).
- `drive.log on`: habilita logs de `taskQuadDriveControl` en runtime.
- `drive.log off`: deshabilita logs de `taskQuadDriveControl` en runtime.
- `drive.log pid on [ms]`: habilita trace forense periódico (`50..1000 ms`, default `100 ms`).
- `drive.log pid off`: deshabilita trace forense PID.
- recomendación operacional: mantener `drive.log pid off` fuera de diagnósticos (al cerrar sesión Telnet se restablece OFF).
- cuando `src=RC`, agrega campos de diagnóstico: `rcRaw`, `rcFilt`, `rcNorm`, `rcFresh`, `rcElig`, `rcBrake`, `rcLatched`, `rcState`, `rcTargetRawMps`, `rcTargetShapedMps`.
- formato forense:  
  `[DRIVE][PIDTRACE] tMs=... src=PI|RC|TEL mode=... targetRawMps=... targetSignedMps=... targetAbsMps=... targetMps=... speedMps=... errMps=... p=... i=... d=... pidUnsat=... pidOutPct=... pidSatPct=... ffBasePct=... ffDeltaPct=... cmdPreSlewPct=... ffActive=Y/N throttleRawPct=... throttleFiltPct=... pwmCmdPct=... pwmDuty=x/y pwmDutyPct=... autoBrakeRawPct=... autoBrakeFiltPct=... brakeAppliedPct=... brakeA_pct=... brakeB_pct=... launchAssistActive=Y/N launchMs=... throttleSaturated=Y/N integratorClamped=Y/N fb=Y/N fs=Y/N ovs=Y/N estop=Y/N inhibit=...`
- eventos críticos con cooldown:
  - `[DRIVE][EVENT] FAILSAFE_ENTER/EXIT`
  - `[DRIVE][EVENT] OVERSPEED_ENTER/EXIT`
  - `[DRIVE][EVENT] THROTTLE_INHIBIT reason=...`

## Debug de frenos (`drive.brake`)

- `drive.brake` o `drive.brake status`: muestra override, porcentaje, angulos actuales, rangos y pines/canales.
- `drive.brake on [pct]` o `drive.brake <pct>`: activa override manual de freno (`0..100`, default `100`). Inhibe throttle mientras `pct > 0`.
- `drive.brake off`: desactiva override manual y vuelve a release/start.
- `drive.brake release <servoA_deg> <servoB_deg>`: ajusta el angulo start/release runtime de ambos servos (`0..180`).
- `drive.brake apply <servoA_deg> <servoB_deg>`: ajusta el angulo end/apply runtime de ambos servos (`0..180`).
- `drive.brake range <relA> <applyA> <relB> <applyB>`: ajusta start/end de ambos servos en una sola linea.
- `drive.brake help`: muestra los comandos de calibración.
- `drive.brake servo A <deg>` / `drive.brake servo B <deg>`: mueve sólo el servo elegido (`0..180°`) y mantiene el otro en el ángulo que tenía al iniciar la calibración. Los movimientos posteriores conservan ambos ángulos de prueba.
- `drive.brake release A <deg>` / `release B <deg>`: ajusta sólo el extremo liberado del servo elegido.
- `drive.brake apply A <deg>` / `apply B <deg>`: ajusta sólo el extremo frenado del servo elegido.
- `drive.brake done`: termina la calibración y devuelve los servos al control normal. `off` también termina calibración y quita el override manual.
- La calibración inhibe el acelerador incluso en el ángulo liberado. Cualquier demanda normal de freno (RC, Pi, E-stop, safety lock, overspeed u override manual) tiene prioridad y actúa sobre ambos servos; al desaparecer, se retoman los ángulos de prueba.
- Al desconectar Telnet termina la calibración. Al terminar puede volver a actuar una consigna RC/Pi vigente: hacer la calibración con tracción físicamente inhabilitada y E-stop accesible. No enviar consignas de velocidad.
- Para conservar un ángulo probado como extremo, indicar su valor explícitamente, por ejemplo `drive.brake release A 30`. Los comandos de extremos no activan calibración; fuera de ella, el control normal usa los extremos nuevos inmediatamente.
- Valores por defecto del firmware: A reposo `15°` / freno `160°`; B reposo `160°` / freno `30°`.
- Los ajustes Telnet son runtime para debug: no se guardan en NVS y al reiniciar vuelven a los valores por defecto del firmware.

## Prueba de banco del cambio a GPIO32

Pendiente de ejecución: requiere autorización del operador, E-stop accesible y
tracción físicamente inhabilitada. No confiar únicamente en PWM cero ni enviar
setpoints de velocidad para esta prueba. Registrar commit/firmware instalado y
medir GPIO32 con multímetro o analizador lógico; Telnet por sí solo no verifica
el nivel eléctrico ni los contactos del relé.

1. Tras cargar el firmware autorizado, arrancar sin solicitudes de marcha
   (RC neutro/FWD, UART sin demanda). Comprobar `drive.dir`: `FWD`, `relay=OFF`,
   `pin=32`, `activeLow=Y`; medir HIGH tras la inicialización. La tarea `Hazard`
   no debe aparecer registrada en `sys.rt`/`sys.stack`.
2. Con la tracción físicamente aislada, ejecutar `drive.pwm on 0` y
   `drive.dir rev`. Comprobar LOW/`REV`/`relay=ON` después de la transición;
   luego `drive.dir fwd` debe devolver HIGH/`FWD`/`relay=OFF`. Verificar con
   captura los retardos de 300 ms antes y 300 ms después (más la resolución del
   ciclo de control), y la inhibición de acelerador durante la conmutación.
3. Repetir en FWD y REV `hazard.status`, `hazard.help`, `hazard.on`,
   `hazard.off`, `hazard.auto`: deben informar deshabilitado/no inicializado,
   sin cambiar GPIO32. En una prueba UART autorizada, alternar únicamente
   `HAZARD` en tramas válidas manteniendo iguales los demás campos y la
   cadencia; confirmar que se decodifica pero no cambia la salida de sentido.
4. Al cerrar Telnet, verificar que no haya actuación de baliza. El cierre sí
   retira el override PWM y puede devolver FWD por la lógica de control
   existente; no confundir esa transición con una escritura de baliza.
5. Finalizar con `drive.dir fwd` y `drive.pwm off`, manteniendo RC/UART sin
   demanda. Comprobar FWD/HIGH y dejar la tracción aislada hasta terminar la
   validación del operador. GPIO4 no debe usarse para baliza ni recibir
   escrituras del firmware.

## Reversa (`PI` firmado + Telnet + RC CH5)

- Pi (`comms`): `ver_flags bit2 = REV_REQ` define el signo del setpoint (`speed_cmd_u16` sigue siendo magnitud).
- Pi (`comms`): `ver_flags bit3 = HAZARD` se conserva y decodifica, pero no tiene efecto físico con la baliza deshabilitada.
- Telnet (`spid.target`): acepta setpoints firmados (`+` FWD, `-` REV) para simular pedidos Pi sin Raspy.
- RC (`CH5/AUX1`): switch alto solicita `REV`, switch bajo solicita `FWD` (aplica histéresis y permite latch corto durante dropout RC).
- Hardware: relé en `GPIO32`, activo en `LOW` (`ON=REV`, `OFF=FWD`; `LOW=REV`, `HIGH=FWD`). GPIO4 queda sin uso por transistor reportado defectuoso; no recibe la baliza.
- Seguridad:
  - Cambio de dirección con secuencia `pre=300ms`, conmutación relé, `post=300ms`.
  - Durante `switching` se inhibe tracción.
  - Sin solicitud efectiva de reversa (`target=0`, `DRIVE_EN=0` o stale) se fuerza `FWD`.
- Clamp/anti-windup REV:
  - Objetivo firmado clamp asimétrico: `+` hasta `spid.max`, `-` hasta `rev.max` (default `1.30 m/s`).
  - Si REV queda clamped y persiste error positivo, el controlador usa `iunwind` escalado (default `x2.5`) para descargar integrador más rápido.
- Flujo recomendado de simulación HIL:
  1. `spid.target 1.0` (FWD)
  2. `spid.target -1.0` (REV)
  3. `spid.target 0` (vuelve a FWD)
  4. `spid.target off`

## Test HIL Speed PID (RC)

Script de pruebas guiadas para validar `speed_pid` y diagnosticar por que no entra RC:

```bash
python3 tools/tests/speed_pid_hil.py --mode interactive
```

Script recomendado para auditoría RT de este branch:

```bash
python3 tools/tests/system_rt_hil.py \
  --host esp32-salus.local \
  --nominal-duration-s 1200 \
  --stress-duration-s 600 \
  --jitter-period-ms 500 \
  --stress-pidtrace-ms 100
```

Validación por defecto del runner para `PiUartRx`: `p95<=800us` y `p99<=2000us`.
Puedes ajustar límites con `--pi-rx-p95-max-us` y `--pi-rx-p99-max-us`.

Opciones utiles:

```bash
python3 tools/tests/speed_pid_hil.py \
  --host esp32-salus.local \
  --port 23 \
  --sample-ms 200 \
  --out artifacts/speed_pid_test_report.json \
  --mode interactive
```

Salida:
- `artifacts/speed_pid_test_report.json`
- `artifacts/speed_pid_test_report.md`

Modo rapido (sin pasos manuales RC, solo baseline + chequeos pasivos):

```bash
python3 tools/tests/speed_pid_hil.py --mode quick
```

Regresión segura del parser Telnet (sin aceleración):

```bash
python3 tools/tests/telnet_command_regression.py --host esp32-salus.local
```

Validación HIL de setpoint firmado (simulación Pi por Telnet):

```bash
python3 tools/tests/reverse_signed_telnet_hil.py --host esp32-salus.local --require-motion
```

Autotuning HIL de reversa (`spid.maxrev` + `spid.awx`, aplica mejor combinación):

```bash
python3 tools/tests/reverse_pid_autotune_hil.py --host esp32-salus.local
```

## Autocalibracion PID velocidad (Telnet)

Autotuner automatico por escalones en `m/s` usando `spid.target`, pensado para banco con ruedas al aire.
El calibrador usa como fuente principal el trace forense `[DRIVE][PIDTRACE]`, priorizando suavidad y estabilidad.

Ejecucion base (guarda artefactos en `artifacts/`):

```bash
python3 tools/tests/speed_pid_autotune.py --host esp32-salus.local
```

Opciones utiles:

```bash
python3 tools/tests/speed_pid_autotune.py \
  --host esp32-salus.local \
  --port 23 \
  --sample-ms 100 \
  --progress-interval-s 2.0 \
  --movement-threshold-mps 0.15 \
  --no-motion-grace-s 4.5 \
  --no-motion-min-target-mps 1.4 \
  --no-motion-min-throttle-pct 30 \
  --max-consecutive-no-motion 2 \
  --out-json artifacts/speed_pid_autotune_report.json \
  --out-csv artifacts/speed_pid_autotune_timeseries.csv \
  --out-failure-json artifacts/speed_pid_failure_diagnostics.json
```

Sin persistir en NVS (solo evaluacion):

Salidas:
- `artifacts/speed_pid_autotune_report.json`
- `artifacts/speed_pid_autotune_report.md`
- `artifacts/speed_pid_autotune_timeseries.csv`
- `artifacts/speed_pid_baseline_vs_candidate.json`
- `artifacts/speed_pid_failure_diagnostics.json`

Condicion previa:
- `comms.status` con Pi no fresca (`lastFrame=NONE` o edad >120 ms), porque el autotune toma control con `spid.target`.
- Persistencia final manual: el script recomienda comandos `spid.*` pero no ejecuta `spid.save` automáticamente.

## Test de throttle minimo efectivo (Hall)

Busca automaticamente el comando minimo de acelerador (via `spid.target`) que realmente produce movimiento medido por Hall.

```bash
python3 tools/tests/find_min_throttle_hil.py --host esp32-salus.local
```

Salidas:
- `artifacts/min_throttle_hil_report.json`
- `artifacts/min_throttle_hil_report.md`

## Recuperación y parada remota en la revisión de diciembre de 2026

El entorno esp32dev-ota-ap hereda esp32dev. La tabla default.csv local tiene
dos slots de 0x140000 bytes y otadata. El binario OTA de aplicación no sustituye
la tabla ni el bootloader instalado. Comprobar en banco que ambos sean compatibles.
Conservar el binario anterior validado, su hash y acceso físico por cable.

### Qué se ejecuta durante el primer arranque OTA

El SDK local habilita CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE. El hook C
verifyRollbackLater aplaza la confirmación automática de Arduino. El supervisor
de src/ota_guard.cpp separa el permiso de actualización de la inhibición
de los actuadores. No se habilita tracción por haber recibido una carga.

| Estado al arrancar | Movimiento | Servicio OTA |
| --- | --- | --- |
| VALID o prueba confirmada | Política normal, incluidas las paradas | Disponible si cumple requisitos |
| PENDING_VERIFY con alternativa y temporizador | Inhibido | Pausado durante la evaluación |
| NEW sin transición, UNDEFINED, registro ausente, no soportado o ilegible | Inhibido | Recuperación |
| Sin alternativa válida en prueba o reversión que devuelve error | Inhibido | Recuperación |

En recuperación se pide freno completo, se fuerza el acelerador al mínimo y
se mantiene deshabilitado el puente de dirección. Se ignoran cambios de
configuración por UART y comandos Telnet de control. La tarea mantiene el AP
de rescate aun si hay otra red disponible y reintenta iniciarlo si pierde IP.
No se programa otro reinicio ni se confirma la imagen en este estado.
Consultar `ota.status` por Telnet para conocer el motivo de hold y la política
de movimiento y carga. `upload=enabled` indica permiso local. Comprobar además
la conectividad y la autenticación con `python3 tools/jetson_ota.py auth`.

La carga requiere clave OTA no vacía, partición alternativa separada y
otadata de al menos 8192 bytes. El cliente valida el hash sin pedir confirmación interactiva.
La nueva carga puede sobrescribir la copia anterior
del otro slot. El servicio OTA de Arduino escribe la aplicación, no sustituye
el bootloader ni la tabla. Si persiste NEW o UNDEFINED después de otra carga,
esta versión vuelve a quedar inhibida. También puede ocurrir con una instalación
por cable sin registro OTA. No hay desbloqueo por temporizador ni por Telnet.
No confundir una actualización disponible con el retorno automático al servicio.

Si no arranca la aplicación, no funciona la radio o falta espacio de actualización,
puede ser necesaria una intervención física. No iniciar la primera OTA sin
recuperación local disponible. Una respuesta AUTH u OK no revela el bootloader
ni el estado de la partición anterior.

- Sólo se acepta una prueba con alternativa arrancable según ESP-IDF. Sin ella
  se mantiene la inhibición y se requiere intervención. No reiniciar a ciegas.
- Mientras se evalúa se pide freno completo desde la inicialización, acelerador
  mínimo y puente de dirección deshabilitado. Se bloquean la configuración de
  dirección UART, nuevas cargas OTA y comandos Telnet salvo consulta de estado.
  El comando Telnet ota.status devuelve pending, validated, normal o hold con motivo.
- Mantener la Jetson transmitiendo estop activo, drive apagado y velocidad cero.
  El botón físico por sí solo no garantiza esas tramas. Durante 5 s continuos
  se exigen UART fresca (120 ms), envío local de telemetría, Hall válido en
  reposo (<0,025 m/s), orden de freno 100 %, lectura de dirección y red AP o
  STA con IP. Límite entre pulsos de las tareas de 250 ms. Esto no prueba
  la posición física de los servos ni la recepción remota o autenticación OTA.
- Al confirmar se levanta la inhibición de prueba. Mantener la parada remota
  hasta validar en banco. Si falla la confirmación o pasan 60 s desde begin,
  se solicita reversión y reinicio. Si la API devuelve error se mantiene hold.
  Un esp_timer a 75 s reinicia si loopTask deja de progresar mientras está
  pendiente. Depende de que la tarea del temporizador siga operativa. No es
  un watchdog físico ni protege un bloqueo anterior a begin. Al reiniciar
  pendiente, el bootloader compatible descarta la imagen en prueba.
- Esta política sólo protege el arranque de firmware que la implemente.
  No corrige fallos posteriores a la confirmación. La aplicación anterior
  puede carecer de estas protecciones. Nunca depender del software para
  inmovilizar durante un reinicio o durante la carga.

### Comprobar una placa sin escribir flash

La Jetson usa CP2102 en /dev/ttyUSB1 como /dev/salus_drive en el contenedor
observado. Revalidar identidad USB y cableado UART0, IO0 y EN. La presencia
del CP2102 no demuestra que funcionen las líneas de autoarranque. El firmware
anterior revisado no expone el hash del bootloader por UART/Telnet y AUTH de
ArduinoOTA sólo demuestra un desafío. No abrir ese puerto con el servicio activo.

En una ventana autorizada con aislamiento físico, operador presente, parada de
emergencia y recuperación local disponible, detener al consumidor UART y usar
únicamente lectura de flash del cargador ROM. Requiere entrar en modo descarga
y reiniciar, incluso si no se escribe. Con esptool 4.11 obtener dos extractos
con read_flash, uno en 0x1000 de 17536 bytes y otro en 0x8000 de 3072 bytes.
No extraer NVS ni evadir protecciones. Si la lectura está restringida, queda
sin verificar. Tras volver a arranque normal comprobar telemetría y estado
antes de rehabilitar cualquier movimiento.

    python3 tools/check_ota_layout.py bootloader_leido.bin particiones_leidas.bin

MATCH identifica exactamente ambos binarios de referencia de Arduino 2.0.17
DIO 40 MHz 4 MB. UNKNOWN indica que se necesita análisis, incluso si sólo
cambió la cabecera. La referencia bootloader_dio_40m.elf reproduce el binario
local mediante elf2image. Su función bootloader_utility_get_selected_boot_partition
incluye las transiciones NEW a PENDING_VERIFY y PENDING_VERIFY a ABORTED.
Comparar archivos compilados localmente no identifica la placa.

### Evidencia y pruebas pendientes

Ejecutar bash tools/tests/ota_guard_regression.sh para probar el supervisor
real en host con IDF, temporizador, UART y sensores simulados. Ejecutar
`python3 tools/tests/ota_recovery_io.py` para probar el despacho de OTA, el
AP de rescate y las salidas con periféricos simulados. En banco,
probar con una segunda placa y una imagen previa conocida. Comprobar arranque
sano, pérdida de UART, reinicio durante prueba y vuelta efectiva al SHA anterior.
Medir tiempos, comprobar freno, centro, límites, parada remota y física, RC y
recuperación de comunicaciones. No realizar un ensayo destructivo en el Rover.
Referencia https://docs.espressif.com/projects/esp-idf/en/v4.4.8/esp32/api-reference/system/ota.html

La parada UART integrada en ad03e5a conserva la orden aceptada al perder datos,
bloquea RC y overrides de tracción y pide 100 % de freno. El [neutro UART](COMMS.md#6-failsafe-de-enlace)
la libera. El latch reside en RAM. Tras reiniciar se espera neutro con freno
completo, sin atribuir el bloqueo a una orden remota.
Nunca depender de esa orden durante OTA. No reanudar la marcha automáticamente.
Prueba local del latch sin hardware con
`c++ -Iinclude tools/tests/uart_estop_latch.cpp -o /tmp/salus-latch && /tmp/salus-latch`.
Pruebas del cliente con `python3 -m unittest tools.tests.test_jetson_ota`.

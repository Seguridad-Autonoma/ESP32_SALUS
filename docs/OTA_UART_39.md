# #39 · WiFi de mantenimiento por UART

## Estado de campo y mantenimiento

### Instalación permanente en campo del 27/12/2026

Instalado `f1cad313` en la ESP32 clásica. Una transferencia desde `bdb10b82` con la herramienta `10f7da7`, entorno `esp32dev-ota-uart`, 916.640 bytes, SHA-256 `9200996905986b9e75e679defb78129820e695a18df4d4d3d612f5d69307ebab`. Jetson en `b649229` con `SALUS_OTA_FIRMWARE_REVISION=f1cad313`. Se reinició el servicio con la parada mantenida y se conservó el perfil anterior. Sin cambios de PID, calibración, parámetros de tracción o prioridades de RC.

- Superadas 108 pruebas del supervisor, los dos perfiles de ventana, el enclavamiento UART y 15 pruebas de la herramienta. En QEMU se comprobó que ambas distribuciones de particiones y la interrupción de arranque seleccionan el respaldo intacto. La prueba de UART tras la vuelta en QEMU falla al inicializar el WiFi del respaldo, igual que el control con ese respaldo solo.
- En la placa real, la Jetson abrió por UART el AP inicialmente apagado y autenticó ArduinoOTA sin imagen. Tras el segundo desafío y el cierre UART, el supervisor exigió cinco segundos de salud continua dentro del límite de 60 s. La revisión quedó validada. El reinicio automático por ese plazo ya no está armado.
- Pasado el minuto se volvió a abrir el AP por UART con la imagen ya válida. Autenticación OTA y nuevo desafío correctos. Cierre confirmado con estado 0 y pendiente 0. Sin Telnet. No se transfirió una segunda imagen desde el firmware nuevo.
- Durante el reinicio hubo tres muestras de control sin actualizar. La primera muestra fresca indicó estop=false con freno 100 % y 0 m/s. La siguiente, 108 ms después, indicó estop=true. La orden de parada de la Jetson siguió activa. No se puede deducir el estado físico durante el hueco.
- Se observó un CRC durante la reapertura posterior a la validación. Hubo 4.000 tramas RX y 2.000 TX sin nuevos CRC ni descartes en los 40 s previos. Tras el cierre, arranque 709575966 estable, 129/129 muestras frescas con parada, 0 m/s y freno 100 %, 1.279 RX y 640 TX sin CRC, errores TX ni descartes. Servicio activo, sin misión ni movimiento solicitado.
- Ramas locales. Sin push ni integración. Quedan pendientes la migración de funciones de diagnóstico, la comparación de rendimiento en condiciones equivalentes y la validación en operación. Estos datos no establecen la causa de #31 ni #38.

El instalador `install-uart` exige el respaldo de bdb10b82 y la revisión de partida bdb10b82. No repetirlo sobre la versión instalada. La selección de firmware y los controles de admisión están en `tools/jetson_ota.py`. El modo `flash` todavía compila el perfil clásico.

Para mantenimiento con el robot detenido y aislado, desde el contenedor activo de la Jetson con el entorno ROS cargado usar `python3 -m salus_control.ota_window status`, luego `open` en lugar de `status`. Verificar el acceso desde el equipo de desarrollo con `python3 tools/jetson_ota.py auth`. Al terminar, ejecutar `python3 -m salus_control.ota_window close` y verificar el estado apagado. El AP se cierra a los diez minutos o al perder la condición de parada. La transferencia síncrona tiene prioridad hasta que finalice.

Antes de un futuro cambio, preparar la revisión autorizada por el controlador y conservar una imagen anterior conocida. La autenticación de tamaño cero de ArduinoOTA dispara OTA_BEGIN_ERROR con UPDATE_ERROR_SIZE antes de seleccionar una partición. Si la imagen está pendiente, el inicio de una transferencia real reinicia la placa antes de escribir en el respaldo. Revisar el orden de las llamadas al actualizar Arduino. La validación utiliza la respuesta del servidor, el cierre explícito y los controles locales. La reversión automática solo protege la fase pendiente. La placa sigue sin acceso a BOOT o recuperación por cable.

## Antecedentes de los ensayos temporales


## Ensayo puntual de reversión

La carga normal de la Jetson sigue seleccionando `esp32dev-ota-ap`. PlatformIO
sigue bloqueando la carga directa del entorno de ensayo. La herramienta incorpora
el modo separado `trial-60` con `--backup` para un ensayo autorizado en
mantenimiento. Solo admite el artefacto exacto de `74f5e235` probado en QEMU
y exige el respaldo exacto de `bdb10b82`. Ambos SHA-256 están fijados en la
herramienta. Una compilación posterior con SHA distinto se rechaza. El respaldo
local no se envía. No se modifica el cargador de arranque ni la tabla de particiones.

El modo autentica por OTA, exige la revisión de partida por el servicio UART
y verifica reposo, parada remota persistente, freno, tracción, RC y ausencia
de misión antes de una transferencia. El operador debe verificar el aislamiento
físico, la alimentación y el E-stop. Ver las condiciones de OTA_TELNET.md.
En la unidad de campo el operador autorizó expresamente este ensayo sin
recuperación por cable. Es una excepción para esta prueba. Si el programa
no llega a iniciar el supervisor o falla el retorno, se puede perder el acceso.

Registrar las revisiones durante la prueba, comprobar la vuelta a bdb10b82,
el nuevo identificador de arranque y la parada, y repetir la autenticación
por OTA sin imagen. No repetir una carga si hay dudas sobre la transferencia.
El éxito del transporte por sí solo no acredita la reversión.

## Ensayo real del 27/12/2026 · Reversión y acceso OTA confirmados

La Jetson b649229 mantuvo la parada remota. El operador confirmó tracción aislada, alimentación estable y E-stop accesible, y autorizó la excepción sin rescate por cable. Robot en reposo, sin misión. Se transfirió una sola imagen de 915.200 bytes, 74f5e235, con SHA-256 `ed4bc7f520472ca98d862db8fcbab34056159fcef9309e010644ea86f5ad4333`. La revisión de partida y final fue bdb10b82.

| Tiempo desde el inicio del registro | Evidencia |
|---|---|
| 0–70,8 s | Firmware de campo, arranque 2802402821. El primer intento venció antes del desafío de autenticación, sin transferencia. El segundo autenticó y transfirió la imagen una vez. |
| 71,7 s | Vuelven las tramas de control. A los 72,25 s se lee 74f5e235. Estado OTA por UART con AP apagado, causa de reset 3 y carga bloqueada. |
| 71,693–131,895 s | 60,202 s de recepción continua. 6.018 tramas de control RX y 3.010 TX, sin incrementos CRC, TX ni bytes descartados. |
| 132,0–140,9 s | Reinicio de retorno sin intervención. Hueco de 8,9 s en el contador RX. Una lectura de revisión venció durante ese intervalo. |
| 141,46 s | La revisión responde bdb10b82. Nuevo arranque 3047500510. |

La duración se estimó con contadores ROS muestreados a 10 Hz. Hubo cuatro errores CRC en la captura completa de 150,3 s, dos anteriores al primer reinicio y uno en cada transición. No se registraron errores de TX. No inferir el estado físico de actuadores durante los huecos de telemetría.

La transferencia informó éxito, pero la verificación inmediata de la ruta tras desconectar devolvió error. Se confirmó la restauración de Ethernet independientemente. Se corrigió la comprobación para esperar hasta cinco segundos a que se retire la ruta temporal sin repetir la carga.

Después de la vuelta se comprobó la autenticación OTA de tamaño cero y un nuevo desafío AUTH. La Jetson eliminó el perfil temporal, WiFi quedó desconectado y Ethernet activo. En la última lectura UART hubo 125/125 muestras frescas, 1.240 tramas RX y 620 TX, sin errores CRC ni TX. Parada activa, freno al 100 %, tracción deshabilitada y velocidad cero. Sin movimiento ni intervención de Telnet.

El ensayo valida este retorno y la autenticación posterior en la unidad de campo. Quedan fuera la apertura y cierre del AP por UART en hardware, una segunda carga completa, la operación permanente sin WiFi y la recuperación ante fallos distintos.

## Línea base del 27/12/2026, 12:57:45 ART

Medición pasiva de 121,017 s a través de ROS. Jetson en 96f1ae3, servicio y controlador activos, mismo arranque 2802402821 que la prueba F de bdb10b8. El firmware se identifica por continuidad con F. No se leyó la flash. Reposo, auto_timeout y velocidad medida cero. Sin solicitudes a Telnet ni acceso adicional al puerto.

| Indicador | Antes |
|---|---:|
| Tramas de control ESP32 → Jetson | 12.111 (100,08 Hz) |
| Tramas Jetson → ESP32 | 6.055 (50,03 Hz) |
| Incrementos CRC / errores TX | 0 / 0 |
| Descartes de sincronización | 864 bytes en 12 grupos de 72 |
| Recepciones drive obsoletas | 0 de 1.210 |
| Intervalo ROS de drive, mediana / p99 / máximo | 99,874 / 114,338 / 208,924 ms |
| F4, muestras / huecos de secuencia | 60 / 0 |
| Edad del ciclo en F4, mediana / máximo | 13,5 / 30 ms |
| Ocupación media estimada ESP32 → Jetson | 8,18 % |

La estimación usa 115200 baudios 8N1, 8 bytes por trama de control, 99 por F4, dos F3 de 43 bytes por segundo y los descartes. No mide picos. Los 72 bytes son compatibles con el formato de WiFiMulti con ocho dígitos de milisegundos. No se capturó el contenido. El máximo de ROS incluye transporte y planificación en Linux. No representa un período del PID. El firmware actual no publica consumo de CPU por núcleo, heap ni desfases de las tareas por este canal. Las cifras anteriores no demuestran mejora de CPU. Registro local en `artifacts/medicion-39/`, SHA-256 del JSONL `3ec4433761b5dc9232197e5e73aac54ed3970a03f58e88aa083b0fadf3dd2d37`.

## Prototipo

El perfil experimental es un ensayo temporal de reversión. Con la imagen pendiente de verificación, otra partición apta para volver y temporizador armado, el WiFi empieza apagado. Se puede abrir, cerrar y volver a abrir el AP por UART, con tracción y dirección inhibidas. Se solicita almacenamiento de configuración WiFi en RAM antes de iniciar la radio. No se enlazan Telnet ni WiFiMulti. Durante el ensayo no se atienden cargas nuevas para preservar la otra partición. La transferencia de firmware sigue siendo exclusivamente por OTA.

El ensayo nunca confirma la imagen, aunque el AP tenga IP y las tareas estén sanas. A los 60 s desde el inicio del ensayo solicita al SDK revertir y reiniciar. Si el bucle se bloquea, un temporizador independiente del bucle solicita reiniciar a los 75 s mientras siga armado. La reversión tras reinicio depende del [cargador de arranque y del estado de la partición anterior](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/ota.html). Estos plazos no cubren un bloqueo previo al armado ni un bloqueo total del sistema.

Si la imagen experimental ya figura como válida, falta un respaldo verificado o falla la reversión, el supervisor mantiene la inhibición y solicita el AP de rescate automáticamente. Solo atiende cargas si hay una partición de destino separada y metadatos suficientes. El rescate depende de que la aplicación y la radio funcionen. No se garantiza poder volver por esa vía. El límite ordinario de diez minutos del AP se prueba con el modo normal simulado. Este perfil nunca habilita ese modo al arrancar. El perfil de producción conserva su política de validación.

El servicio de mantenimiento existente usa un único escritor. Se conserva la familia de dirección 0x10–1F. En la trama AA F1 y respuesta F2 se reservan 0x20 (estado), 0x21 (apertura) y 0x22 (cierre). Se conservan ticket, ocho bytes de datos, CRC y codificación por nibbles. Datos de consulta en cero. Respuesta de ocho bytes con resultado, estado, causa de reset del SDK, indicador de ensayo (1 implica carga bloqueada) y testigo de 32 bits little-endian. Apertura y cierre requieren el testigo reciente de un solo uso y cuatro ceros. Caduca en 3 s. Evita reenvíos accidentales y no autentica al operador. La aceptación es asíncrona. Confirmar el estado por lectura. La respuesta Ready solo acredita AP con IP. El cliente muestra `upload=blocked` durante el ensayo y `upload=unverified` en los demás casos. ArduinoOTA.begin no garantiza que el puerto responda.

La apertura requiere parada remota en la Jetson, trama fresca con parada y freno al 100 %, tracción deshabilitada, consigna cero, Hall válido en reposo, freno aplicado y RC sin armar ni retener fuente. La ventana mantiene el bloqueo de tracción y dirección. Si se pierde la condición, se cierra el AP y se espera una parada válida antes de volver a la política normal. No se envía orden de movimiento. El aislamiento físico no se detecta por software.

## Antes de considerar integración

1. Resolver la vía de rescate independiente si el programa arranca pero fallan UART, credenciales, servicio, revisión o red. Mantener el perfil desplegado mientras falte esta garantía.
2. Verificar en hardware recuperable dos actualizaciones OTA consecutivas, revisión distinta en cada una, autenticación real, arranque, reversión, corte de enlace y fallos de arranque. Probar pérdida de UART y RC con tracción aislada. Validar las salidas físicas desde el encendido. Ninguna prueba de host acredita estos puntos.
3. Migrar las funciones que hoy dependen de Telnet (SPID y NVS, Hall, registros de tareas, dirección, calibración y herramientas). En este perfil experimental esas funciones de Telnet quedan inaccesibles.
4. Repetir captura en reposo y comparar por separado una carga de trabajo controlada. Añadir medición equivalente en ambas variantes de CPU, memoria dinámica, latencia al primer freno y dispersión temporal del PID. No atribuir el reinicio de #38 a la radio con estas mediciones.

## Validación local y riesgos abiertos

- Las pruebas de host ejercitan la tarea real con red, reloj y actuadores simulados. Cubren rechazo en movimiento y por RC, caducidad y reutilización del testigo, permiso de parada, apertura y cierre, vencimiento, UART antigua, fallo de encendido y apagado, validación y rescate. El perfil habitual conserva sus pruebas independientes.
- Pasaron 36 escenarios del supervisor de referencia y 36 del ensayo, incluidas pérdida de tareas, temporizador, imagen ya válida y reversión rechazada. Se verificaron 200 ciclos UART con y sin diagnósticos. Pasaron 84 pruebas focalizadas de ROS y dos ciclos simulados de apertura y cierre. Esas pruebas iniciales fueron de software. La verificación física posterior se describe arriba.
- El controlador b649229 de la Jetson sustituyó a 96f1ae3. Mantiene el permiso de dirección separado de la revisión de radio 74f5e235. El servicio siguió activo durante todo el ensayo. La herramienta pasó 13 pruebas de host.
- Un AP puede tener IP aunque el servidor no acepte una nueva carga. Antes de habilitar esta arquitectura en campo hace falta asegurar recuperación si una imagen inicia y valida correctamente las tareas, pero la siguiente carga falla. Mantener una vía de rescate independiente de la aplicación candidata y probar el regreso a una imagen conocida.

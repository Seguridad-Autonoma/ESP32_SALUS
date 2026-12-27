# #39 · Ventana OTA por UART — prototipo local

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
- Pasaron 36 escenarios del supervisor de referencia y 36 del ensayo, incluidas pérdida de tareas, temporizador, imagen ya válida y reversión rechazada. Se verificaron 200 ciclos UART con y sin diagnósticos. Pasaron 84 pruebas focalizadas de ROS y dos ciclos simulados de apertura y cierre. No hubo transferencia ni reinicio físicos.
- En la Jetson observada (96f1ae3) está activo el servicio de mantenimiento, pero el cliente instalado admite operaciones 0–15 y espera la revisión f16f7d09. El perfil requiere las operaciones 32–34 y una revisión diferente. Preparar y comprobar primero un cliente compatible con la transición de versiones, manteniendo la comprobación de revisión. Falta desacoplar el rescate de esa dependencia, sin perder las comprobaciones que protegen las escrituras. No se cambió la herramienta de transferencia.
- Un AP puede tener IP aunque el servidor no acepte una nueva carga. Antes de habilitar esta arquitectura en campo hace falta asegurar recuperación si una imagen inicia y valida correctamente las tareas, pero la siguiente carga falla. Mantener una vía de rescate independiente de la aplicación candidata y probar el regreso a una imagen conocida.

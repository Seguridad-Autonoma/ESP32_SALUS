# Regulación continua del acelerador · 26 de diciembre de 2026

## Versión ensayada

ESP32 clásica, entorno `esp32dev-ota-ap`, Jetson `salus_robot@2b5ebd2`. La prueba E usó `bdb10b8` y el binario OTA de 1 025 712 bytes con SHA-256 `8952abb21e8dc2af48f1450ec5f9fea65581fe62008eb2ce109f11ec9fe16240`. El cliente informó transferencia correcta y la placa devolvió `validated` con un nuevo identificador de arranque. El hash identifica el archivo enviado. No se leyó la flash.

La placa recargó 30/55 desde NVS. Se verificó 30/65 **solo en RAM**, PID 10/2/0 y máximo de 4,17 m/s. Tras un reinicio se debe volver a comprobar la curva en mantenimiento. La integración conserva los valores persistidos y los valores predeterminados. Ver [control de velocidad](../SPID_ACCEL_PID.md) y [mantenimiento OTA](../OTA_TELNET.md).

## Comparación de campo

Una pasada autónoma de cinco minutos por versión, con igual curva y ganancias. C usó `25c4cad` (borrado de I), D `6dc3a17` (retención parcial) y E `bdb10b8` (regulación continua). GPS RTK fijo, orden final automática de 1,60 m/s sin freno solicitado. Se exige que la orden final y el objetivo de placa permanezcan en 1,60 durante la ventana previa. Se descartaron además ventanas con órdenes distintas en el diario del controlador. Hall filtrado y GPS se emparejaron con tolerancia de 90 ms. Los tiempos de ventana se solapan. Las maniobras y pendientes no están controladas.

| Ventana | Versión | Pares | GPS medio (m/s) | Déficit (m/s) | Desvío GPS (m/s) | Hall menos GPS (m/s) | PWM medio |
|---|---|---:|---:|---:|---:|---:|---:|
| 5 s | C | 481 | 1,419 | 0,181 | 0,105 | 0,0281 | 128,9439 |
| 5 s | D | 429 | 1,4483 | 0,1517 | 0,0679 | 0,0324 | 129,2704 |
| 5 s | E | 424 | 1,4816 | 0,1184 | 0,0556 | 0,0316 | 132,191 |
| 10 s | C | 441 | 1,4244 | 0,1756 | 0,101 | 0,0277 | 128,6531 |
| 10 s | D | 353 | 1,4562 | 0,1438 | 0,0668 | 0,0309 | 129,0992 |
| 10 s | E | 354 | 1,4945 | 0,1055 | 0,0426 | 0,0298 | 132,3531 |
| 20 s | C | 392 | 1,4202 | 0,1798 | 0,0993 | 0,0273 | 128,602 |
| 20 s | D | 215 | 1,4439 | 0,1561 | 0,0696 | 0,033 | 128,6372 |
| 20 s | E | 244 | 1,4972 | 0,1028 | 0,0378 | 0,0262 | 132,5492 |

Con objetivo y rampa estables en ±0,6 s y orden constante en ±0,65 s se observaron 11, 14 y 0 entradas en modo completo. En E hubo otras 12 entradas durante transiciones. El máximo GPS de crucero en E fue 1,68 m/s. En recta se predijeron 1,508 m/s y desvío de 0,021 m/s. El modelo subestimó la dispersión y carece de frenado mecánico identificado.

E comenzó a las 20:33:54 ART y duró 300,019 s. El registro contiene 2302 muestras F4 sin huecos de secuencia y 600 GPS, sin reinicios ni activación observada de failsafe. Se contaron cuatro errores TX adicionales, cero CRC nuevos y 2100 incrementos de rx_parse_drops. A las 20:35:50,536 el controlador recibió una orden de seguridad con estop y freno del 100 %. A los 115 ms volvió a recibir 1,60 m/s. La rampa y la integral se reiniciaron. Sin contrastar el diario, la ventana de 10 s en E tenía 372 muestras, media de 1,483 y desvío de 0,071. El contraste excluyó 18 muestras de E y ninguna de C ni D.

## Límites y seguimiento

El observador Hall de 35 ms se evalúa en paralelo y no controla el acelerador. Antes del reinicio inesperado de las 18:25 se obtuvieron 145 pares de avance con RTK fijo. Error absoluto medio de 0,0380 m/s para el observador y 0,0485 para el filtro del PID. Solo se recibieron 2747 de 5000 secuencias del observador. La causa del reinicio sigue abierta. Las pasadas C, D y E se midieron por UART sin Telnet durante la marcha.

- [ESP32 #27](https://github.com/Seguridad-Autonoma/ESP32_SALUS/issues/27) sigue pendiente de banco para las tres consignas, RC, parada, freno, pérdida de enlace y reversión.
- [ESP32 #28](https://github.com/Seguridad-Autonoma/ESP32_SALUS/issues/28) requiere reproducir los pulsos anómalos y determinar su origen.
- [ROS #414](https://github.com/Seguridad-Autonoma/salus_robot/issues/414) requiere capturar también /cmd_vel y /cmd_vel_safe en la misma ventana que las demás señales.
- [ROS #425](https://github.com/Seguridad-Autonoma/salus_robot/issues/425) mantiene pendientes las pruebas de caducidad, desconexión y recuperación. La evidencia de campo no sustituye la prueba de frenado físico en descenso.

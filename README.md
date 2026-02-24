# IC - Entrega Práctica 1 (IoT)

## Descripción
Este repositorio contiene la **Entrega Práctica 1** de la asignatura *Internet de las Cosas (IC)*, con dos ejercicios en Arduino:

- `Ejercicio_1A.ino`: registro de eventos con RTC, interrupciones y almacenamiento en memoria flash (SPIFFS), usando modos de bajo consumo.
- `Ejercicio_1B.ino`: planificación y balanceo de carga con hebras (ChibiOS/ChRt), controlando el *system load* y los periodos de ejecución.

## Integrantes
- Wail Ben El Hassane Boudhar
- Mohamed O. Haroun Zarkik

## Estructura del proyecto
- `Ejercicio_1A.ino`
- `Ejercicio_1B.ino`

## Requisitos
### Hardware
- Placa Arduino compatible con las librerías usadas (familia MKR recomendada).

### Software
- Arduino IDE 2.x (o Arduino CLI).
- Librerías para `Ejercicio_1A.ino`:
  - `RTCZero`
  - `Arduino_MKRMEM`
  - `ArduinoLowPower`
- Librería para `Ejercicio_1B.ino`:
  - `ChRt` (Bill Greiman): https://github.com/greiman/ChRt

## Configuración importante
### `Ejercicio_1A.ino`
- Flag `READ_MODE`:
  - `false`: modo normal (registra eventos en `datos.txt`).
  - `true`: modo lectura (muestra contenido del archivo por puerto serie).
- Usa una interrupción externa en el pin `5` (`INPUT_PULLUP`) y alarma RTC periódica.

### `Ejercicio_1B.ino`
En la configuración de ChibiOS (`chconf.h`) deben estar activados:
- `CH_DBG_THREADS_PROFILING = TRUE`
- `CH_CFG_NO_IDLE_THREAD = TRUE`

Además, `CH_CFG_TIME_QUANTUM` debe ser distinto de `0` para *round-robin*.

## Cómo ejecutar
1. Abre el archivo del ejercicio en Arduino IDE.
2. Verifica que las librerías requeridas estén instaladas.
3. Selecciona la placa y el puerto correctos.
4. Compila y sube el sketch.
5. Abre el monitor serie para observar logs y comportamiento.

## Resultados esperados
- `Ejercicio_1A`: creación/escritura de `datos.txt`, registro temporal de alarmas RTC e interrupciones externas.
- `Ejercicio_1B`: medición de carga por hebra, cálculo de carga global, y ajuste dinámico de carga para respetar periodos.



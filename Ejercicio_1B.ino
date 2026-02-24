/* ======================================================================= *\
* Grado en Ingeniería Informática - Internet de las Cosas, IC - Grupo 42 - Práctica II
* Miembros:
* - Wail Ben El Hassane Boudhar
* - Mohamed O. Haroun Zarkik
/* ======================================================================= *\

/* ======================================================================= *\
 *  Ejemplo ChibiOS-3 modificado (con extra opcional: picos aleatorios + histéresis)
 *  Basado en el guion de la práctica (Guion_Practica_1B.pdf). :contentReference[oaicite:1]{index=1}
 *
 *  Cambios principales:
 *   - Rangos min/max por hebra
 *   - Picos aleatorios (opcional)
 *   - Histéresis / suavizado para distinguir picos puntuales de sobrecarga real
 *   - Lógica de ajuste cíclico mejorada (incrementos/decrementos con límites)
 *
 *  IMPORTANTE: en ChRt/src/rt/templates/chconf.h
 *    - CH_DBG_THREADS_PROFILING debe activarse (TRUE) 
 *    - CH_CFG_NO_IDLE_THREAD debe activarse (TRUE)
 *
 *  Requiere la librería ChRt (Bill Greiman)
 *    https://github.com/greiman/ChRt
\* ======================================================================= */

#include <ChRt.h>
#include <Arduino.h>
#include <math.h>

//------------------------------------------------------------------------------
// Configuración adicional
//------------------------------------------------------------------------------
#define USE_DOUBLE FALSE  // TRUE = double precision (más costosa)
#define CYCLE_MS 1000
#define NUM_THREADS 5  // top + 3 workers + idle(loop)

// Opciones extra
#define ENABLE_RANDOM_SPIKES false  // activa la carga aleatoria puntual
#define ENABLE_HYSTERESIS true      // activa histéresis / tolerancia
#define HYSTERESIS_COUNT_OVER 3     // ciclos consecutivos para considerar sobrecarga
#define HYSTERESIS_COUNT_UNDER 3    // ciclos consecutivos para considerar retorno a normal
#define EMA_ALPHA 0.4f              // alpha para suavizado exponencial del system load

#define LOAD_THRESHOLD 85.0f   // queremos system load <= 85%
#define LOAD_STEP 10           // incremento/decremento por ajuste (iteraciones)
#define PERIOD_TOLERANCE_MS 5  // tolerancia para periodos en ms

char thread_name[NUM_THREADS][15] = { "top",
                                      "worker_1", "worker_2", "worker_3",
                                      "idle" };

// Periodos (ms)
volatile uint32_t threadPeriod_ms[NUM_THREADS] = { CYCLE_MS, 200, 100, 200, 0 };

// Cada hebra tiene MIN, MAX y valor actual (en iteraciones)
volatile int threadLoadMin[NUM_THREADS] = { 0, 10, 20, 10, 0 };
volatile int threadLoadMax[NUM_THREADS] = { 0, 200, 300, 200, 0 };
volatile int threadLoad[NUM_THREADS] = { 0, 10, 20, 10, 0 };  // valor inicial = min

// Para picos aleatorios: porcentaje máximo adicional (0..100) sobre la carga actual
volatile int threadRandomMaxPct[NUM_THREADS] = { 0, 20, 30, 20, 0 };  // 20% picos etc.

volatile uint32_t threadEffectivePeriod_ms[NUM_THREADS] = { 0 };
volatile uint32_t threadCycle_ms[NUM_THREADS] = { 0 };

// Estructuras para medición por ticks
typedef struct {
  thread_t *thd;
  systime_t lastSampleTime_i;
  sysinterval_t lastPeriod_i;
  sysinterval_t ticksTotal;
  sysinterval_t ticksPerCycle;
  float loadPerCycle_per;
} threadLoad_t;

typedef struct {
  threadLoad_t threadLoad[NUM_THREADS];
  uint32_t idling_per;
} systemLoad_t;

systemLoad_t sysLoad;

// top thread semaphore y working areas
BSEMAPHORE_DECL(top_sem, true);
static THD_WORKING_AREA(waTop, 384);
static THD_WORKING_AREA(waWorker1, 256);
static THD_WORKING_AREA(waWorker2, 256);
static THD_WORKING_AREA(waWorker3, 256);

// Variables para histéresis / suavizado
static float systemLoadEMA = 0.0f;
static int overCount = 0;
static int underCount = 0;

//------------------------------------------------------------------------------
// top: estimador y balanceador
//------------------------------------------------------------------------------
static THD_FUNCTION(top, arg) {
  (void)arg;
  bool ledState = LOW;
  int adjustThreadIdx = 1;  // recorrerá 1..3 de forma circular

  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, ledState);

  memset(&sysLoad, 0, sizeof(sysLoad));

  systime_t lastTime_i = 0;
  systime_t period_i = TIME_MS2I(CYCLE_MS);

  // reset semaforo
  chBSemReset(&top_sem, true);

  // Inicializar EMA con 0
  systemLoadEMA = 0.0f;
  overCount = 0;
  underCount = 0;

  while (!chThdShouldTerminateX()) {
    // Espera hasta el siguiente ciclo
    systime_t deadline_i = lastTime_i + period_i;
    if (deadline_i > chVTGetSystemTimeX())
      chBSemWaitTimeout(&top_sem, sysinterval_t(deadline_i - chVTGetSystemTimeX()));

    // timestamp común
    lastTime_i = chVTGetSystemTimeX();

    // recolectar ticks
    uint32_t accumTicks = 0;
    for (int tid = 1; tid < NUM_THREADS; tid++) {
      threadLoad_t *thdLoad = &(sysLoad.threadLoad[tid]);
      thdLoad->lastSampleTime_i = lastTime_i;
      systime_t ticks = chThdGetTicksX(thdLoad->thd);
      thdLoad->ticksPerCycle = ticks - thdLoad->ticksTotal;
      thdLoad->ticksTotal = ticks;
      accumTicks += thdLoad->ticksPerCycle;
    }

    // prev: si accumTicks == 0 evitar división por cero (caso extremo)
    if (accumTicks == 0) accumTicks = 1;

    float idleLoad = 0.0f;
    bool periodsRespected = true;

    for (int tid = 1; tid < NUM_THREADS; tid++) {
      threadLoad_t *thdLoad = &sysLoad.threadLoad[tid];
      thdLoad->loadPerCycle_per = (100.0f * (float)thdLoad->ticksPerCycle) / (float)accumTicks;

      if (tid == NUM_THREADS - 1) {  // idle
        idleLoad = thdLoad->loadPerCycle_per;
      }

      // Comprobar periodos (solo worker 1..3)
      if (tid >= 1 && tid <= 3) {
        if (threadEffectivePeriod_ms[tid] > threadPeriod_ms[tid] + PERIOD_TOLERANCE_MS) {
          periodsRespected = false;
        }
      }

      SerialUSB.print(thread_name[tid]);
      SerialUSB.print(" CPU(%): ");
      SerialUSB.print(thdLoad->loadPerCycle_per);
      SerialUSB.print("  Load(iter): ");
      SerialUSB.print(threadLoad[tid]);
      SerialUSB.print("  PeriodEff(ms): ");
      SerialUSB.println(threadEffectivePeriod_ms[tid]);
    }

    float systemLoad = 100.0f - idleLoad;

    // Suavizar lectura del system load (EMA) si ENABLE_HYSTERESIS
    if (ENABLE_HYSTERESIS) {
      systemLoadEMA = (EMA_ALPHA * systemLoad) + ((1.0f - EMA_ALPHA) * systemLoadEMA);
    } else {
      systemLoadEMA = systemLoad;
    }

    SerialUSB.print("System Load (inst): ");
    SerialUSB.print(systemLoad);
    SerialUSB.print("%  EMA: ");
    SerialUSB.print(systemLoadEMA);
    SerialUSB.print("%  Idle: ");
    SerialUSB.println(idleLoad);

    // Lógica de histéresis: contar lecturas consecutivas por encima / por debajo del umbral
    bool considerOverload = false;
    if (ENABLE_HYSTERESIS) {
      if (systemLoadEMA >= LOAD_THRESHOLD) {
        overCount++;
        underCount = 0;
      } else {
        underCount++;
        overCount = 0;
      }
      if (overCount >= HYSTERESIS_COUNT_OVER) considerOverload = true;
      if (underCount >= HYSTERESIS_COUNT_UNDER) considerOverload = false;
      // Nota: considerOverload sólo usado más abajo para decidir bajadas agresivas
    } else {
      considerOverload = (systemLoadEMA >= LOAD_THRESHOLD);
    }

    // Balanceo: si periodos respetados y carga por debajo de umbral -> intentar subir carga
    if (periodsRespected && systemLoadEMA < LOAD_THRESHOLD) {
      // aumentamos carga cíclicamente en un worker
      if (adjustThreadIdx >= 1 && adjustThreadIdx <= 3) {
        if (threadLoad[adjustThreadIdx] < threadLoadMax[adjustThreadIdx]) {
          threadLoad[adjustThreadIdx] += LOAD_STEP;
          if (threadLoad[adjustThreadIdx] > threadLoadMax[adjustThreadIdx])
            threadLoad[adjustThreadIdx] = threadLoadMax[adjustThreadIdx];
          SerialUSB.print("Increased load of thread ");
          SerialUSB.println(adjustThreadIdx);
        }
      }
      adjustThreadIdx++;
      if (adjustThreadIdx > 3) adjustThreadIdx = 1;
    }
    // Si no se respetan periodos o se detecta sobrecarga sostenida -> reducir carga
    else if (!periodsRespected || considerOverload) {
      // reducir la última hebra ajustada
      int lastIdx = adjustThreadIdx - 1;
      if (lastIdx < 1) lastIdx = 3;
      if (threadLoad[lastIdx] > threadLoadMin[lastIdx]) {
        threadLoad[lastIdx] -= LOAD_STEP;
        if (threadLoad[lastIdx] < threadLoadMin[lastIdx])
          threadLoad[lastIdx] = threadLoadMin[lastIdx];
        SerialUSB.print("Reduced load of thread ");
        SerialUSB.println(lastIdx);
      } else {
        // si ya está en min, probar con la siguiente para amortiguar carga
        for (int t = 1; t <= 3; t++) {
          int idx = ((lastIdx + t - 1) % 3) + 1;
          if (threadLoad[idx] > threadLoadMin[idx]) {
            threadLoad[idx] -= LOAD_STEP;
            if (threadLoad[idx] < threadLoadMin[idx])
              threadLoad[idx] = threadLoadMin[idx];
            SerialUSB.print("Reduced load of thread (fallback) ");
            SerialUSB.println(idx);
            break;
          }
        }
      }
    }

    SerialUSB.println();
    // cambiar LED
    ledState = (ledState == HIGH) ? LOW : HIGH;
    digitalWrite(LED_BUILTIN, ledState);
  }
}

//------------------------------------------------------------------------------
// Worker: realiza cálculo según threadLoad y posibilidad de pico aleatorio
//------------------------------------------------------------------------------
static THD_FUNCTION(worker, arg) {
  int worker_ID = (int)arg;
  sysinterval_t period_i = TIME_MS2I(threadPeriod_ms[worker_ID]);
  systime_t deadline_i = chVTGetSystemTimeX();
  systime_t lastBeginTime_i = 0;

  while (!chThdShouldTerminateX()) {
    systime_t beginTime_i = chVTGetSystemTimeX();
    threadEffectivePeriod_ms[worker_ID] = TIME_I2MS(beginTime_i - lastBeginTime_i);

    int base_niter = threadLoad[worker_ID];

    // Calcular incremento por picos aleatorios (si activo)
    int extra_niter = 0;
    if (ENABLE_RANDOM_SPIKES && threadRandomMaxPct[worker_ID] > 0) {
      int pct = (int)random(0, threadRandomMaxPct[worker_ID] + 1);  // 0..maxPct
      extra_niter = (base_niter * pct) / 100;                       // proporcional
    }

    int niter = base_niter + extra_niter;
#if USE_DOUBLE
    double num = 10;
#else
    float num = 10;
#endif

    for (int iter = 0; iter < niter; iter++) {
#if USE_DOUBLE
      num = exp(num) / (1 + exp(num));
#else
      num = expf(num) / (1 + expf(num));
#endif
    }

    deadline_i += period_i;
    lastBeginTime_i = beginTime_i;
    threadCycle_ms[worker_ID] = TIME_I2MS(chVTGetSystemTimeX() - beginTime_i);
    if (deadline_i > chVTGetSystemTimeX()) {
      chThdSleepUntil(deadline_i);
    }
  }
}

//------------------------------------------------------------------------------
// chSetup: crea hebras
//------------------------------------------------------------------------------
void chSetup() {
  // Comprobaciones de configuración
  if (CH_CFG_TIME_QUANTUM == 0) {
    SerialUSB.println("You must set CH_CFG_TIME_QUANTUM to a non-zero value in");
#if defined(__arm__)
    SerialUSB.print("src/<board type>/chconfig<board>.h");
#elif defined(__AVR__)
    SerialUSB.print("src/avr/chconfig_avr.h");
#endif
    SerialUSB.println(" to enable round-robin scheduling.");
    while (true) {}
  }
  SerialUSB.print("CH_CFG_TIME_QUANTUM: ");
  SerialUSB.println(CH_CFG_TIME_QUANTUM);

  if (CH_CFG_NO_IDLE_THREAD == FALSE) {
    SerialUSB.println("You must set CH_CFG_NO_IDLE_THREAD to TRUE");
  }

  // Crear top thread
  sysLoad.threadLoad[0].thd = chThdCreateStatic(waTop, sizeof(waTop),
                                                NORMALPRIO + 2, top, (void *)threadPeriod_ms[0]);

  // Crear workers
  sysLoad.threadLoad[1].thd = chThdCreateStatic(waWorker1, sizeof(waWorker1),
                                                NORMALPRIO + 1, worker, (void *)1);
  sysLoad.threadLoad[2].thd = chThdCreateStatic(waWorker2, sizeof(waWorker2),
                                                NORMALPRIO + 1, worker, (void *)2);
  sysLoad.threadLoad[3].thd = chThdCreateStatic(waWorker3, sizeof(waWorker3),
                                                NORMALPRIO + 1, worker, (void *)3);

  // this thread = idle(loop)
  sysLoad.threadLoad[4].thd = chThdGetSelfX();
}

//------------------------------------------------------------------------------
// setup() y loop()
//------------------------------------------------------------------------------
void setup() {
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  SerialUSB.begin(115200);
  while (!SerialUSB) { ; }

  if (!CH_DBG_THREADS_PROFILING) {
    SerialUSB.println("You must set CH_DBG_THREADS_PROFILING to TRUE in");
    SerialUSB.print("src/rt/templates/chconf.h ");
    while (true) {}
  }
  if (!CH_CFG_NO_IDLE_THREAD) {
    SerialUSB.println("You must set CH_CFG_NO_IDLE_THREAD to TRUE in");
    SerialUSB.print("src/rt/templates/chconf.h ");
    while (true) {}
  }

  // seed random with tick-based value
  randomSeed((unsigned long)chVTGetSystemTimeX());

  SerialUSB.println("Hit any key + ENTER to start ...");
  while (!SerialUSB.available()) { delay(10); }

  // Inicializar RTOS
  delay(1000);
  chBegin(chSetup);
}

// loop() es idle
void loop() {}

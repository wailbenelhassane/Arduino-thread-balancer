/********************************************************************************************
* Ingeniería Informática - Internet de las Cosas, IC - Grupo 41 - Práctica I
* Autores:
*   Wail Ben El Hassane Boudhar
*   Mohamed O. Haroun Zarkik
********************************************************************************************/
#include <time.h>
#include <RTCZero.h>
#include <Arduino_MKRMEM.h>
#include <ArduinoLowPower.h>

// Variables RTC
RTCZero rtc;
volatile uint32_t _period_sec = 0;
volatile uint16_t _rtcFlag = 0;

// Variables flash
Arduino_W25Q16DV flash(SPI1, FLASH_CS);   // Chip de memoria externa
char filename[] = "datos.txt";

// Variables de interrupción y flags
const int externalPin = 5;
volatile uint16_t _externalFlag = 0;

// Configuración: si true, leer fichero; si false, comportamiento normal
#define READ_MODE false

#define elapsedMilliseconds(since_ms)  (uint32_t)(millis() - since_ms)

// --------------------------------------------------------------------------------
// Prototipos
// --------------------------------------------------------------------------------
void prepareFlash();
bool setDateTime(const char* date_str, const char* time_str);
void logDateTime();
void setPeriodicAlarm(uint32_t period_sec, uint32_t offsetFromNow_sec);
void externalCallback();
void alarmCallback();
void readFileContents();

// --------------------------------------------------------------------------------
// Setup
// --------------------------------------------------------------------------------

void setup() 
{
  pinMode(LORA_RESET, OUTPUT);
  digitalWrite(LORA_RESET, LOW);
  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(externalPin, INPUT_PULLUP);

  LowPower.attachInterruptWakeup(externalPin, externalCallback, FALLING);

  SerialUSB.begin(9600);
  while(!SerialUSB) {;}
  

  prepareFlash();

  uint32_t t_start_ms = millis();
  digitalWrite(LED_BUILTIN, HIGH);
  SerialUSB.print("Starting at: ");
  SerialUSB.print(__DATE__);
  SerialUSB.print(" ");
  SerialUSB.println(__TIME__);

  rtc.begin();

  if (!setDateTime(__DATE__, __TIME__)) {
    SerialUSB.println("setDateTime() failed!\nExiting ...");
    while (1) { ; }
  }

  while(elapsedMilliseconds(t_start_ms) < 3000) { delay(1); }
  digitalWrite(LED_BUILTIN, LOW);

  _rtcFlag = 0;

  LowPower.attachInterruptWakeup(RTC_ALARM_WAKEUP, alarmCallback, CHANGE);
  // Si se observan los logs, se podrá comprobar que realiza los guardados cada aproximadamente 11 segundos
  // debido a que el ejercicio no deja claro que deban ser 10 segundos en la alarma o, 10 segundos a nivel de muestra,
  // que podría conseguirse reduciendo la periocidad a 9 segundos, ya que el montaje y escritura del sistema de archivos,
  // conlleva una penalización inevitable.
  setPeriodicAlarm(10, 10);

  SerialUSB.end();
  LowPower.sleep();
}

// --------------------------------------------------------------------------------
// Loop
// --------------------------------------------------------------------------------
void loop()
{
  SerialUSB.begin(9600);
  while(!SerialUSB ) {;} 

  // En caso de que se registren tanto la interrupción de la alarma como la externa
  // se monta en el loop el sistema de archivos, para evitar la penalización de montarlo dos veces
  int res = filesystem.mount();
  if (res != SPIFFS_OK && res != SPIFFS_ERR_NOT_A_FS) {
    SerialUSB.println("Mount error");
    SerialUSB.end();
    LowPower.sleep();
    return;
  }

  // Se hace uso de una macro para el preprocesador, evitando cargar en el ejecutable final código que no fuese necesario
  #if READ_MODE
    readFileContents();
  #else
    if (_rtcFlag) {
      logDateTime();
      _rtcFlag--;
      if (_rtcFlag) SerialUSB.println("WARNING: Unattended RTC alarm events!");
      digitalWrite(LED_BUILTIN, LOW);
    }
    
    if (_externalFlag) {
      _externalFlag--;
      logExternalInterruption();
    }
  #endif

  filesystem.unmount();

  SerialUSB.end();
  LowPower.sleep();
}

// --------------------------------------------------------------------------------
// Preparar memoria FLASH
// --------------------------------------------------------------------------------
void prepareFlash() {
  SerialUSB.println("=== Iniciando preparación de la memoria flash ===");
  flash.begin();

  int res = filesystem.mount();
  filesystem.unmount();

  SerialUSB.println("Montando sistema de archivos ...");
  res = filesystem.mount();
  if (res != SPIFFS_OK && res != SPIFFS_ERR_NOT_A_FS) {
    SerialUSB.print("Error en mount(): ");
    SerialUSB.println(res);
    while (1);
  }

  #if !READ_MODE
    SerialUSB.println("Creando fichero datos.txt ...");
    File file = filesystem.open(filename, CREATE | TRUNCATE);
    if (!file) {
      SerialUSB.println("Error creando el fichero.");
      while (1);
    }
    file.close();
  # endif

  filesystem.unmount();
  SerialUSB.println("=== Memoria flash preparada ===");
}

// --------------------------------------------------------------------------------
// Ajustar fecha y hora
// --------------------------------------------------------------------------------
bool setDateTime(const char * date_str, const char * time_str)
{
  char month_str[4];
  char months[12][4] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
  uint16_t i, mday, month, hour, min, sec, year;

  if (sscanf(date_str, "%3s %hu %hu", month_str, &mday, &year) != 3) return false;
  if (sscanf(time_str, "%hu:%hu:%hu", &hour, &min, &sec) != 3) return false;

  for (i = 0; i < 12; i++) {
    if (!strncmp(month_str, months[i], 3)) { month = i + 1; break; }
  }
  if (i == 12) return false;

  rtc.setTime((uint8_t)hour,(uint8_t)min,(uint8_t)sec);
  rtc.setDate((uint8_t)mday,(uint8_t)month,(uint8_t)(year-2000));
  return true;
}

// --------------------------------------------------------------------------------
// Guardar fecha y hora en archivo
// Se crean dos funciones para hacerlas lo más rápida posibles al eliminar la complejidad 
// que supone las estructuras de control, además que las hacen más legibles.
// --------------------------------------------------------------------------------
const char *weekDay[7] = { "Sun","Mon","Tue","Wed","Thr","Fri","Sat" };
void logDateTime()
{
  struct tm stm = getTime();

  char dateTime[64];
  snprintf(dateTime,sizeof(dateTime),"%s %4u/%02u/%02u %02u:%02u:%02u\n",
           weekDay[stm.tm_wday], stm.tm_year+1900, stm.tm_mon+1, stm.tm_mday,
           stm.tm_hour, stm.tm_min, stm.tm_sec);

  SerialUSB.print(dateTime);

  File file = filesystem.open(filename, WRITE_ONLY | APPEND);
  if (!file) {
    SerialUSB.println("No se pudo abrir el fichero para escritura.");
    filesystem.unmount();
    return;
  }

  file.write((void*)dateTime, strlen(dateTime));

  file.close();
}

void logExternalInterruption()
{ 
  struct tm stm = getTime();

  char dateTime[64];
  snprintf(dateTime,sizeof(dateTime),"External Interruption at: %s %4u/%02u/%02u %02u:%02u:%02u\n",
           weekDay[stm.tm_wday], stm.tm_year+1900, stm.tm_mon+1, stm.tm_mday,
           stm.tm_hour, stm.tm_min, stm.tm_sec);

  SerialUSB.print(dateTime);

  File file = filesystem.open(filename, WRITE_ONLY | APPEND);
  if (!file) {
    SerialUSB.println("No se pudo abrir el fichero para escritura.");
    filesystem.unmount();
    return;
  }

  file.write((void*)dateTime, strlen(dateTime));

  file.close();
}

struct tm getTime() {
  time_t epoch = rtc.getEpoch();
  struct tm stm;
  gmtime_r(&epoch,&stm);
  return stm;
}
// --------------------------------------------------------------------------------
// Programar alarma periódica
// --------------------------------------------------------------------------------
void setPeriodicAlarm(uint32_t period_sec, uint32_t offsetFromNow_sec)
{
  _period_sec = period_sec;
  rtc.setAlarmEpoch(rtc.getEpoch() + offsetFromNow_sec);
  rtc.enableAlarm(rtc.MATCH_YYMMDDHHMMSS);
}

// --------------------------------------------------------------------------------
// Callbacks
// --------------------------------------------------------------------------------
// Para controlar la histérisis se controla que las señales tengan una pequeña diferencia 
volatile uint32_t lastInterruptTime = 0;
// Este valor fue decidido en base a nuestra experiencia de uso, y minimizar el tiempo.
const uint32_t DEBOUNCE_DELAY_MS = 30;

void externalCallback() {
  uint32_t currentTime = millis();
  
  if (currentTime - lastInterruptTime < DEBOUNCE_DELAY_MS) {
    return;
  }
  
  lastInterruptTime = currentTime;
  _externalFlag++;
  digitalWrite(LED_BUILTIN,HIGH);
}

void alarmCallback() {
  _rtcFlag++;
  digitalWrite(LED_BUILTIN,HIGH);
  rtc.setAlarmEpoch(rtc.getEpoch()+_period_sec);
}

// --------------------------------------------------------------------------------
// Leer archivo (función independiente)
// --------------------------------------------------------------------------------
void readFileContents() {

  File file = filesystem.open(filename, READ_ONLY);
  if (!file) {
    SerialUSB.print("Opening file "); SerialUSB.print(filename);
    SerialUSB.println(" failed. Aborting ...");
    filesystem.unmount();
    return;
  }

  SerialUSB.println("Reading file contents:\n\t");

  while(!file.eof()) {
    char c;
    int bytes_read = file.read(&c, sizeof(c));
    if (bytes_read) {
      SerialUSB.print(c);
    }
  }

  file.close();
  SerialUSB.println("File closed");
}

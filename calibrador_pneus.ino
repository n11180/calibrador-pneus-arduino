/*
  CALIBRADOR AUTOMÁTICO DE PNEUS (estilo posto de gasolina)
  Placa: Arduino Uno / Nano

  FUNCIONAMENTO
  - Você escolhe a pressão alvo com os botões + e -.
  - Aperta INICIAR: o Arduino enche (ou esvazia) em pulsos curtos, para a
    mangueira e mede a pressão real com a válvula fechada, e repete até
    chegar no alvo. Apita ao terminar.
  - Apertar INICIAR durante o processo cancela.
  - + e - juntos (no modo parado): alterna PSI <-> BAR.

  HARDWARE
  - Sensor de pressão 0,5-4,5 V (transdutor automotivo 0-100 psi, 3 fios)  -> A0
  - LCD 16x2 com módulo I2C (endereço 0x27, ou 0x3F)                       -> SDA/SCL (A4/A5)
  - Botão +  -> D2   | Botão -  -> D3   | Botão INICIAR -> D4  (cada um entre pino e GND,
                                                              usa INPUT_PULLUP)
  - Relé 1: compressor            -> D5
  - Relé 2: válvula de enchimento -> D6  (solenoide, normalmente fechada)
  - Relé 3: válvula de descarga   -> D7  (solenoide, normalmente fechada)
  - Buzzer ativo                  -> D8

  Biblioteca necessária: "LiquidCrystal I2C" (Frank de Brabander)

  SEGURANÇA (importante!)
  - Use uma válvula de alívio mecânica no circuito, ajustada acima da pressão máxima
    desejada. Software sozinho não basta para um sistema pressurizado.
  - Sensor fora da faixa, pressão acima do limite ou tempo excedido = tudo desligado.
*/

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <EEPROM.h>

// ---------------- Pinos ----------------
const uint8_t PIN_SENSOR      = A0;
const uint8_t PIN_BTN_UP      = 2;
const uint8_t PIN_BTN_DOWN    = 3;
const uint8_t PIN_BTN_START   = 4;
const uint8_t PIN_COMPRESSOR  = 5;
const uint8_t PIN_VALV_ENCHE  = 6;
const uint8_t PIN_VALV_DESCE  = 7;
const uint8_t PIN_BUZZER      = 8;

const bool RELE_ATIVO_BAIXO = true;   // maioria dos módulos de relé: true

// ---------------- Configurações ----------------
const float VREF            = 5.0;      // tensão de referência do ADC
const float SENSOR_MAX_PSI  = 100.0;    // fundo de escala do sensor
const float SENSOR_V_MIN    = 0.5;      // tensão em 0 psi
const float SENSOR_V_MAX    = 4.5;      // tensão em fundo de escala

const float PSI_MIN_ALVO    = 10.0;
const float PSI_MAX_ALVO    = 50.0;     // máximo que o usuário pode escolher
const float PSI_LIMITE_SEG  = 60.0;     // acima disso: falha e desliga tudo
const float TOLERANCIA_PSI  = 0.5;      // "chegou" se |erro| <= isso

const unsigned long TEMPO_ASSENTAR_MS = 700;     // espera com válvulas fechadas antes de medir
const unsigned long TEMPO_MAX_TOTAL_MS = 240000; // 4 min de limite por ciclo
const uint8_t       MAX_INVERSOES      = 6;      // evita ficar "caçando" o alvo

// ---------------- Estado ----------------
enum Estado : uint8_t { PARADO, PULSO_ENCHE, PULSO_DESCE, ASSENTAR, CONCLUIDO, FALHA };
Estado estado = PARADO;

LiquidCrystal_I2C lcd(0x27, 16, 2);

float alvoPsi = 32.0;
float pressaoPsi = 0.0;
bool  usaBar = false;
bool  sensorOk = true;

unsigned long tInicioCiclo = 0, tEstado = 0, duracaoPulso = 0, tUltimaLeitura = 0, tUltimoLcd = 0;
int8_t ultimaDirecao = 0;       // +1 encheu, -1 esvaziou
uint8_t inversoes = 0;
const char *msgFalha = "";

// ---------------- Relés ----------------
void rele(uint8_t pino, bool ligado) {
  digitalWrite(pino, (ligado ^ RELE_ATIVO_BAIXO) ? HIGH : LOW);
}
void tudoDesligado() {
  rele(PIN_COMPRESSOR, false);
  rele(PIN_VALV_ENCHE, false);
  rele(PIN_VALV_DESCE, false);
}

// ---------------- Sensor ----------------
float lerPressaoPsi() {
  long soma = 0;
  for (uint8_t i = 0; i < 16; i++) { soma += analogRead(PIN_SENSOR); delayMicroseconds(200); }
  float v = (soma / 16.0) * VREF / 1023.0;
  sensorOk = (v >= SENSOR_V_MIN - 0.15 && v <= SENSOR_V_MAX + 0.15);
  float psi = (v - SENSOR_V_MIN) / (SENSOR_V_MAX - SENSOR_V_MIN) * SENSOR_MAX_PSI;
  return psi < 0 ? 0 : psi;
}

// ---------------- Botões ----------------
struct Botao {
  uint8_t pino; bool estavel; bool ultimaLeitura; unsigned long tMudanca; unsigned long tPress;
  bool evento;   // verdadeiro por 1 loop quando acabou de ser pressionado
};
Botao btnUp   = {PIN_BTN_UP,    false, false, 0, 0, false};
Botao btnDown = {PIN_BTN_DOWN,  false, false, 0, 0, false};
Botao btnGo   = {PIN_BTN_START, false, false, 0, 0, false};

void atualizaBotao(Botao &b) {
  bool lido = (digitalRead(b.pino) == LOW);
  b.evento = false;
  if (lido != b.ultimaLeitura) { b.tMudanca = millis(); b.ultimaLeitura = lido; }
  if (millis() - b.tMudanca > 30 && lido != b.estavel) {
    b.estavel = lido;
    if (lido) { b.evento = true; b.tPress = millis(); }
  }
}

// ---------------- Buzzer ----------------
void bipe(unsigned int ms) { digitalWrite(PIN_BUZZER, HIGH); delay(ms); digitalWrite(PIN_BUZZER, LOW); }

// ---------------- Conversões / display ----------------
float paraUnidade(float psi) { return usaBar ? psi * 0.0689476f : psi; }

void linhaLcd(uint8_t linha, const char *txt) {
  char buf[17];
  snprintf(buf, sizeof(buf), "%-16s", txt);
  lcd.setCursor(0, linha);
  lcd.print(buf);
}

void formataValor(char *dest, size_t n, const char *rotulo, float psi) {
  char num[10];
  dtostrf(paraUnidade(psi), 1, usaBar ? 2 : 1, num);
  snprintf(dest, n, "%s%s %s", rotulo, num, usaBar ? "BAR" : "PSI");
}

void atualizaLcd() {
  char l1[20], l2[20];
  formataValor(l1, sizeof(l1), "Alvo:  ", alvoPsi);
  switch (estado) {
    case PARADO:      formataValor(l2, sizeof(l2), "Atual: ", pressaoPsi); break;
    case PULSO_ENCHE: strcpy(l2, "Enchendo...");   break;
    case PULSO_DESCE: strcpy(l2, "Esvaziando..."); break;
    case ASSENTAR:    strcpy(l2, "Medindo...");    break;
    case CONCLUIDO:   formataValor(l2, sizeof(l2), "OK! ", pressaoPsi); break;
    case FALHA:       strcpy(l1, "FALHA:"); strncpy(l2, msgFalha, sizeof(l2) - 1); l2[sizeof(l2) - 1] = 0; break;
  }
  linhaLcd(0, l1);
  linhaLcd(1, l2);
}

// ---------------- Controle ----------------
void falha(const char *msg) {
  tudoDesligado();
  msgFalha = msg;
  estado = FALHA;
  for (uint8_t i = 0; i < 3; i++) { bipe(300); delay(150); }
  atualizaLcd();
}

void iniciaCiclo() {
  EEPROM.put(0, alvoPsi);
  tInicioCiclo = millis();
  ultimaDirecao = 0;
  inversoes = 0;
  tEstado = millis();
  estado = ASSENTAR;          // primeiro mede com tudo fechado
}

void cancela() { tudoDesligado(); estado = PARADO; bipe(100); }

void iniciaPulso(float erro) {
  // Pulsos proporcionais ao erro: longos longe do alvo, curtos perto (evita ultrapassar)
  int8_t dir = (erro > 0) ? +1 : -1;
  if (ultimaDirecao != 0 && dir != ultimaDirecao) inversoes++;
  ultimaDirecao = dir;
  float e = fabs(erro);
  if (dir > 0) {
    duracaoPulso = constrain((unsigned long)(e * 120.0), 120UL, 2000UL);
    rele(PIN_COMPRESSOR, true);
    rele(PIN_VALV_ENCHE, true);
    estado = PULSO_ENCHE;
  } else {
    duracaoPulso = constrain((unsigned long)(e * 80.0), 60UL, 1000UL);
    rele(PIN_VALV_DESCE, true);
    estado = PULSO_DESCE;
  }
  tEstado = millis();
}

// ---------------- Setup / Loop ----------------
void setup() {
  pinMode(PIN_BTN_UP, INPUT_PULLUP);
  pinMode(PIN_BTN_DOWN, INPUT_PULLUP);
  pinMode(PIN_BTN_START, INPUT_PULLUP);
  pinMode(PIN_COMPRESSOR, OUTPUT);
  pinMode(PIN_VALV_ENCHE, OUTPUT);
  pinMode(PIN_VALV_DESCE, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  tudoDesligado();

  lcd.init();
  lcd.backlight();
  linhaLcd(0, "Calibrador");
  linhaLcd(1, "de Pneus");
  bipe(150);
  delay(1200);

  float salvo;
  EEPROM.get(0, salvo);
  if (!isnan(salvo) && salvo >= PSI_MIN_ALVO && salvo <= PSI_MAX_ALVO) alvoPsi = salvo;

  pressaoPsi = lerPressaoPsi();
}

void loop() {
  atualizaBotao(btnUp);
  atualizaBotao(btnDown);
  atualizaBotao(btnGo);

  // --- Segurança, sempre ativa ---
  if (estado == PULSO_ENCHE || estado == PULSO_DESCE || estado == ASSENTAR) {
    if (millis() - tInicioCiclo > TEMPO_MAX_TOTAL_MS) { falha("Tempo excedido"); return; }
  }

  switch (estado) {
    case PARADO:
    case CONCLUIDO:
    case FALHA: {
      // leitura periódica da pressão com tudo fechado
      if (millis() - tUltimaLeitura > 300) {
        tUltimaLeitura = millis();
        pressaoPsi = lerPressaoPsi();
        if (estado == PARADO && !sensorOk) { falha("Sensor fora faixa"); break; }
      }
      if (estado == FALHA) {
        if (btnGo.evento) { estado = PARADO; }   // reconhece e volta
        break;
      }
      // troca de unidade: + e - juntos
      if ((btnUp.evento && btnDown.estavel) || (btnDown.evento && btnUp.estavel)) {
        usaBar = !usaBar;
        break;
      }
      // ajuste do alvo (passo 1 psi ou 0,1 bar; segurar repete)
      float passo = usaBar ? 0.1f / 0.0689476f : 1.0f;
      static unsigned long tRep = 0;
      bool repete = (millis() - tRep > 120);
      if (btnUp.evento || (btnUp.estavel && !btnDown.estavel && millis() - btnUp.tPress > 500 && repete)) {
        alvoPsi = constrain(alvoPsi + passo, PSI_MIN_ALVO, PSI_MAX_ALVO); tRep = millis(); estado = PARADO;
      }
      if (btnDown.evento || (btnDown.estavel && !btnUp.estavel && millis() - btnDown.tPress > 500 && repete)) {
        alvoPsi = constrain(alvoPsi - passo, PSI_MIN_ALVO, PSI_MAX_ALVO); tRep = millis(); estado = PARADO;
      }
      if (btnGo.evento) { iniciaCiclo(); }
      break;
    }

    case ASSENTAR:
      if (btnGo.evento) { cancela(); break; }
      if (millis() - tEstado >= TEMPO_ASSENTAR_MS) {
        pressaoPsi = lerPressaoPsi();
        if (!sensorOk)                    { falha("Sensor fora faixa"); break; }
        if (pressaoPsi > PSI_LIMITE_SEG)  { falha("Pressao excessiva"); break; }
        float erro = alvoPsi - pressaoPsi;
        if (fabs(erro) <= TOLERANCIA_PSI || inversoes >= MAX_INVERSOES) {
          tudoDesligado();
          estado = CONCLUIDO;
          bipe(500); delay(150); bipe(500);
        } else {
          iniciaPulso(erro);
        }
      }
      break;

    case PULSO_ENCHE:
    case PULSO_DESCE:
      if (btnGo.evento) { cancela(); break; }
      if (millis() - tEstado >= duracaoPulso) {
        tudoDesligado();
        tEstado = millis();
        estado = ASSENTAR;
      }
      break;
  }

  if (millis() - tUltimoLcd > 150) { tUltimoLcd = millis(); atualizaLcd(); }
}

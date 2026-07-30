// esp32-oled-i2c-test - teste de bancada para OLED I2C no ESP32
//
// Modulos OLED de 1.3" e 0.96" (128x64) sao visualmente identicos mas usam
// controladores diferentes - SH1106 ou SSD1306. Este sketch escaneia o
// barramento, acha o endereco e alterna entre os drivers: o que desenhar a
// moldura encostada nas bordas, sem faixa de lixo, e o certo.
//
// Se nada responder nos pinos preferidos, ele varre os outros pares de PINS[]
// e fica repetindo ate achar - da para corrigir a fiacao com a placa ligada,
// sem regravar.
//
// Arduino IDE:
//   Placa .......: ESP32 Dev Module (ESP32 by Espressif Systems)
//   Biblioteca ..: U8g2 (olikraus) - Gerenciador de Bibliotecas
//   Monitor .....: 115200 baud
//
// Ligacao padrao: VCC=3V3, GND=GND, SDA=GPIO18, SCL=GPIO19

#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>

// Pares de pinos testados, em ordem. O primeiro e o esperado.
struct PinPair {
  int8_t sda;
  int8_t scl;
};
static const PinPair PINS[] = {
    {18, 19},  // fiacao da bancada: SDA=18, SCL=19
    {19, 18},  // idem, invertido (caso os fios estejam trocados)
    {21, 22},  // I2C default do ESP32 classico
    {15, 2},
    {4, 5},
};
static const uint8_t N_PINS = sizeof(PINS) / sizeof(PINS[0]);

static int8_t PIN_SDA = PINS[0].sda;
static int8_t PIN_SCL = PINS[0].scl;

#define I2C_HZ 400000UL  // caia para 100000 se o cabo for longo/ruim

// 1 = so pisca a tela inteira via comandos crus (debug de alimentacao/painel);
// 0 = roda as paginas de teste normais com o U8g2.
#define MODO_PAINEL_BLINK 0

// 1 = modo comparacao: so a tela da moldura, com o nome do driver escrito
// nela, 8s em cada driver - da tempo de julgar qual esta certo.
// 0 = ciclo completo das 5 paginas de teste.
#define MODO_COMPARA_DRIVER 0

// Indice em DRIVERS[] a usar sempre; -1 alterna entre todos.
// 1 = SSD1306 128x64, o do modulo 0.96" desta bancada.
#define DRIVER_FIXO 1

#if MODO_COMPARA_DRIVER
static const uint32_t PAGE_MS = 8000;
static const uint8_t N_PAGES = 1;
#else
static const uint32_t PAGE_MS = 2500;
static const uint8_t N_PAGES = 5;
#endif

// Pinos entram em runtime (u8x8_SetPin), por isso U8X8_PIN_NONE aqui.
// Os tres combos cobrem o que aparece nesses modulos: 1.3" costuma ser SH1106
// e 0.96" costuma ser SSD1306, em 128x64 ou 128x32.
U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2_sh1106(U8G2_R0, U8X8_PIN_NONE);
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2_ssd1306(U8G2_R0, U8X8_PIN_NONE);
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2_ssd1306_32(U8G2_R0, U8X8_PIN_NONE);

static U8G2 *const DRIVERS[] = {&u8g2_sh1106, &u8g2_ssd1306, &u8g2_ssd1306_32};
static const char *const DRIVER_NAMES[] = {"SH1106 128x64", "SSD1306 128x64",
                                           "SSD1306 128x32"};
static const uint8_t N_DRIVERS = sizeof(DRIVERS) / sizeof(DRIVERS[0]);

static uint8_t oled_addr = 0x00;  // 7 bits
static uint8_t drv = DRIVER_FIXO >= 0 ? DRIVER_FIXO : 0;  // indice em DRIVERS[]
static uint8_t page = 0;
static uint32_t frames = 0;

static U8G2 &disp() { return *DRIVERS[drv]; }
static const char *drvName() { return DRIVER_NAMES[drv]; }

// ---------------------------------------------------------------- scan I2C

// Varre um par de pinos e devolve o endereco do OLED (0x00 se nao achar)
static uint8_t scanPair(int8_t sda, int8_t scl) {
  uint8_t found = 0x00;
  uint8_t count = 0;

  Wire.end();  // libera o barramento antes de reconfigurar os pinos
  if (!Wire.begin(sda, scl, I2C_HZ)) {
    Serial.printf("  SDA=%d SCL=%d: Wire.begin falhou\n", sda, scl);
    return 0x00;
  }

  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  SDA=%d SCL=%d -> 0x%02X\n", sda, scl, addr);
      count++;
      if (addr == 0x3C || addr == 0x3D) found = addr;  // enderecos tipicos de OLED
    }
  }
  if (count == 0) Serial.printf("  SDA=%d SCL=%d: nada respondeu\n", sda, scl);
  return found;
}

// GPIOs do ESP32 classico que servem como SDA/SCL (saida push-pull).
// Fora: 6-11 (flash), 34-39 (so entrada), 12 (strapping MTDI - um pull-up
// externo nele pode impedir o boot seguinte).
// Fora tambem 16/17: sao a PSRAM em modulos WROVER.
static const int8_t SWEEP_PINS[] = {4,  5,  13, 14, 15, 18, 19,
                                    21, 22, 23, 25, 26, 27, 32, 33, 2};
static const uint8_t N_SWEEP = sizeof(SWEEP_PINS) / sizeof(SWEEP_PINS[0]);

// Diagnostico passivo: so LE os pinos, nunca dirige (dirigir pino a esmo
// derruba a placa - GPIO16/17 sao PSRAM em modulo WROVER, e o consumo extra
// pode dar brownout).
//
// Um I2C ligado tem pull-up fisico (4k7 na plaquinha do OLED). Com pulldown
// interno (~45k) ligado, o pino so continua HIGH se houver pull-up externo
// forte - ou seja, onde o modulo esta de fato conectado.
static void diagPullups() {
  Serial.println(F("\n--- pinos com pull-up externo (onde o modulo esta) ---"));
  bool any = false;

  for (uint8_t i = 0; i < N_SWEEP; i++) {
    int8_t p = SWEEP_PINS[i];
    pinMode(p, INPUT);
    delayMicroseconds(50);
    bool solto = digitalRead(p);

    pinMode(p, INPUT_PULLDOWN);
    delayMicroseconds(200);
    bool contra_pd = digitalRead(p);

    pinMode(p, INPUT);  // devolve o pino ao estado neutro

    if (solto && contra_pd) {
      // GPIO5 e GPIO15 sao strapping e ja vem com pull-up interno de fabrica:
      // aparecem mesmo com a placa vazia, nao sao sinal do modulo
      bool strapping = (p == 5 || p == 15);
      Serial.printf("  GPIO%-2d: pull-up%s\n", p,
                    strapping ? " (strapping interno - esperado, ignore)" : "  <<< MODULO AQUI");
      if (!strapping) any = true;
    }
  }

  if (!any) {
    Serial.println(F("  nenhum pino alem dos strapping ve pull-up."));
    Serial.println(F("  => o modulo nao esta eletricamente ligado a esta placa"));
    Serial.println(F("     (sem VCC, sem GND comum ou fio/solda aberta)."));
  }
}

// Roda a lista de pares ate achar um OLED; fixa PIN_SDA/PIN_SCL no que achou
static uint8_t scanI2C() {
  Serial.println(F("\n--- scan I2C ---"));
  for (uint8_t i = 0; i < N_PINS; i++) {
    uint8_t addr = scanPair(PINS[i].sda, PINS[i].scl);
    if (addr) {
      PIN_SDA = PINS[i].sda;
      PIN_SCL = PINS[i].scl;
      Serial.printf("--- OLED em 0x%02X (SDA=%d SCL=%d) ---\n", addr, PIN_SDA, PIN_SCL);
      return addr;
    }
  }
  return 0x00;
}

// ------------------------------------------------------------ paginas teste

// Todas as paginas leem W/H do driver ativo, para servirem tanto ao 128x64
// quanto ao 128x32.

// 1) Identificacao: driver em teste, endereco, pinos
static void pageInfo(U8G2 &u) {
  const uint8_t H = u.getDisplayHeight();
  char buf[32];

  u.setFont(u8g2_font_6x10_tr);
  u.drawStr(0, 8, drvName());
  snprintf(buf, sizeof(buf), "0x%02X  SDA%d SCL%d", oled_addr, PIN_SDA, PIN_SCL);
  u.drawStr(0, 19, buf);

  if (H >= 64) {
    snprintf(buf, sizeof(buf), "%lu kHz", (unsigned long)(I2C_HZ / 1000));
    u.drawStr(0, 34, buf);
    snprintf(buf, sizeof(buf), "frames %lu", (unsigned long)frames);
    u.drawStr(0, 48, buf);
    u.drawStr(0, 62, "borda ->");
  } else {
    snprintf(buf, sizeof(buf), "%lukHz  frames %lu", (unsigned long)(I2C_HZ / 1000),
             (unsigned long)frames);
    u.drawStr(0, 30, buf);
  }
}

// 2) Moldura + cruz: revela offset de coluna (driver errado desloca 2px
//    e deixa uma faixa de lixo numa das laterais)
static void pageFrame(U8G2 &u) {
  const uint8_t W = u.getDisplayWidth(), H = u.getDisplayHeight();

  u.drawFrame(0, 0, W, H);
  u.drawFrame(2, 2, W - 4, H - 4);
  u.drawLine(0, 0, W - 1, H - 1);
  u.drawLine(W - 1, 0, 0, H - 1);
  // escreve o driver ativo na propria tela: nao precisa olhar o serial
  u.setFont(u8g2_font_6x10_tr);
  const char *s = drvName();
  u.drawStr((W - u.getStrWidth(s)) / 2, H / 2 - 2, s);
  const char *s2 = "borda ok?";
  u.drawStr((W - u.getStrWidth(s2)) / 2, H / 2 + 9, s2);
  // marcadores de canto: os 4 devem aparecer inteiros
  u.drawBox(0, 0, 4, 4);
  u.drawBox(W - 4, 0, 4, 4);
  u.drawBox(0, H - 4, 4, 4);
  u.drawBox(W - 4, H - 4, 4, 4);
}

// 3) Xadrez 1px: pixel morto, coluna presa e ghosting aparecem aqui
static void pageChecker(U8G2 &u) {
  const uint8_t W = u.getDisplayWidth(), H = u.getDisplayHeight();
  for (uint8_t y = 0; y < H; y++)
    for (uint8_t x = (y & 1); x < W; x += 2) u.drawPixel(x, y);
}

// 4) Gradiente de barras + fontes
static void pageBars(U8G2 &u) {
  const uint8_t W = u.getDisplayWidth(), H = u.getDisplayHeight();
  const uint8_t bw = W / 8;

  for (uint8_t i = 0; i < 8; i++) u.drawBox(i * bw, 0, bw, (H / 8) + i * (H / 32));
  u.setFont(u8g2_font_6x10_tr);
  u.drawStr(0, H - 12, "Fontes: 0123456789");
  u.setFont(u8g2_font_4x6_tr);
  u.drawStr(0, H - 2, "texto pequeno 4x6 legivel?");
}

// 5) Animacao: confirma refresh continuo (I2C nao travou)
static void pageAnim(U8G2 &u) {
  const uint8_t W = u.getDisplayWidth(), H = u.getDisplayHeight();
  uint8_t p = (frames * 2) % W;

  u.setFont(u8g2_font_6x10_tr);
  u.drawStr(0, 10, "animacao / refresh");
  u.drawFrame(0, H / 2 - 6, W, 12);
  u.drawBox(2, H / 2 - 4, p, 8);
  char buf[16];
  snprintf(buf, sizeof(buf), "%u%%", (p * 100) / (W - 1));
  u.drawStr(W - 24, H - 2, buf);
}

// ------------------------------------------------------------------- setup

// Teste cru, sem U8g2: liga o painel e manda "entire display ON" (0xA5), que
// acende todos os pixels no proprio controlador, sem depender da GDDRAM.
// Acendeu tudo -> painel vivo, problema e de driver/buffer.
// Continuou apagado com o I2C dando ACK -> painel ou alimentacao do charge pump.
static void panelAliveTest() {
  const uint8_t cmds[] = {
      0xAE,        // display off
      0x8D, 0x14,  // charge pump ON (SSD1306)
      0xAD, 0x8B,  // DC-DC ON (SH1106)
      0x81, 0xFF,  // contraste maximo
      0xA6,        // nao invertido
      0xA5,        // ENTIRE DISPLAY ON - acende tudo
      0xAF,        // display on
  };

  Serial.println(F("\n--- teste cru: acendendo o painel inteiro (0xA5) ---"));
  bool ok = true;
  for (uint8_t i = 0; i < sizeof(cmds); i++) {
    Wire.beginTransmission(oled_addr);
    Wire.write(0x00);  // control byte: comando
    Wire.write(cmds[i]);
    if (Wire.endTransmission() != 0) {
      Serial.printf("  falhou no comando 0x%02X\n", cmds[i]);
      ok = false;
    }
    delay(5);
  }
  Serial.println(ok ? F("  comandos aceitos (ACK). A TELA ACENDEU INTEIRA?")
                    : F("  houve NACK: barramento instavel"));
  delay(4000);  // tempo de olhar

  Wire.beginTransmission(oled_addr);  // 0xA4: volta a mostrar a RAM
  Wire.write(0x00);
  Wire.write(0xA4);
  Wire.endTransmission();
}

static void beginDisplay() {
  U8G2 &u = disp();
  u8x8_t *x = u.getU8x8();

  // O U8g2 refaz o Wire.begin() por conta propria no init; se o barramento
  // ja estiver aberto o core 3.x recusa com ESP_ERR_INVALID_STATE.
  Wire.end();
  u8x8_SetPin(x, U8X8_PIN_I2C_CLOCK, PIN_SCL);
  u8x8_SetPin(x, U8X8_PIN_I2C_DATA, PIN_SDA);

  u.setI2CAddress(oled_addr << 1);  // U8g2 usa endereco de 8 bits
  u.setBusClock(I2C_HZ);            // precisa vir antes do begin()
  u.begin();
  u.setContrast(255);
  Serial.printf("display iniciado com driver %s\n", drvName());
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println(F("\n=== teste OLED 1.3\" I2C ==="));

  // fica tentando ate achar: da para corrigir a fiacao com a placa ligada
  while ((oled_addr = scanI2C()) == 0x00) {
    diagPullups();
    Serial.println(F("!! nenhum OLED em 0x3C/0x3D."));
    Serial.println(F("   confira VCC (3V3), GND comum, cabo e pull-ups (4k7)."));
    Serial.println(F("   repetindo em 2s..."));
    delay(2000);
  }

  panelAliveTest();  // o Wire ja esta aberto nos pinos certos aqui

#if MODO_PAINEL_BLINK
  Serial.println(F("\n=== modo blink: tela inteira acende/apaga a cada 1.5s ==="));
  Serial.println(F("    troque a alimentacao do modulo (3V3 <-> 5V/VIN) e observe."));
  return;  // nao inicializa o U8g2 nesse modo
#endif

  beginDisplay();
}

// Manda um comando cru ao controlador
static void oledCmd(uint8_t c) {
  Wire.beginTransmission(oled_addr);
  Wire.write(0x00);
  Wire.write(c);
  Wire.endTransmission();
}

void loop() {
#if MODO_PAINEL_BLINK
  static bool on = false;
  on = !on;
  if (on) {
    oledCmd(0x8D); oledCmd(0x14);  // charge pump SSD1306
    oledCmd(0xAD); oledCmd(0x8B);  // DC-DC SH1106
    oledCmd(0x81); oledCmd(0xFF);  // contraste maximo
    oledCmd(0xA5);                 // acende todos os pixels
    oledCmd(0xAF);                 // display on
  } else {
    oledCmd(0xAE);  // display off
  }
  Serial.println(on ? F("  >> ACESO (tela toda)") : F("  >> apagado"));
  delay(1500);
  return;
#endif

  static uint32_t t_page = 0;

  U8G2 &u = disp();
  u.clearBuffer();
  switch (MODO_COMPARA_DRIVER ? 1 : page) {
    case 0: pageInfo(u); break;
    case 1: pageFrame(u); break;
    case 2: pageChecker(u); break;
    case 3: pageBars(u); break;
    default: pageAnim(u); break;
  }
  u.sendBuffer();
  frames++;

  if (millis() - t_page >= PAGE_MS) {
    t_page = millis();
    page++;
    if (page >= N_PAGES) {  // acabou o ciclo
      page = 0;
      if (DRIVER_FIXO < 0) {  // sem driver fixo: passa para o proximo
        drv = (drv + 1) % N_DRIVERS;
        Serial.printf("--> trocando para %s\n", drvName());
        beginDisplay();
      }
    }
  }

  delay(30);
}

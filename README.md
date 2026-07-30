# esp32-oled-i2c-test

Sketch Arduino de bancada para testar displays **OLED I2C** (SH1106 / SSD1306)
em ESP32. Ele descobre sozinho onde o display está, qual é o endereço e qual
controlador usar — e, quando a tela não acende, diz se o problema é elétrico,
de biblioteca ou do próprio painel.

## Para que serve

Você acabou de soldar um OLED numa placa e ele não acende. As perguntas são
sempre as mesmas: o fio está no pino certo? o endereço é 0x3C ou 0x3D? é
SH1106 ou SSD1306? a biblioteca está errada, ou o display morreu? Este sketch
responde as quatro, em ordem, sem que você precise regravar entre uma tentativa
e outra.

## Requisitos

| Item | Versão |
|------|--------|
| Placa | ESP32 Dev Module (core *ESP32 by Espressif Systems*) |
| Biblioteca | [U8g2](https://github.com/olikraus/u8g2) (olikraus), via Gerenciador de Bibliotecas |
| Monitor serial | 115200 baud |

## Ligação

| OLED | ESP32  |
|------|--------|
| VCC  | 3V3    |
| GND  | GND    |
| SDA  | GPIO18 |
| SCL  | GPIO19 |

Outros pinos funcionam: o sketch também varre `19/18` (fios trocados), `21/22`
(I2C padrão do ESP32), `15/2` e `4/5`. Para fixar os seus, edite `PINS[]`.

## O que ele faz, na ordem

1. **Varre os pares de pinos** procurando resposta em 0x3C/0x3D e imprime o que
   achou. Não achando nada, roda o diagnóstico de pull-up e repete a cada 2 s —
   dá para arrumar a fiação com a placa energizada.
2. **Diagnóstico de pull-up** (só quando o scan falha): lê — nunca dirige — os
   GPIOs e aponta quais têm pull-up externo, ou seja, onde o módulo está de
   fato ligado. GPIO5 e GPIO15 aparecem sempre e são marcados como "ignore":
   são strapping pins, já vêm com pull-up interno de fábrica.
3. **Teste cru do painel**: manda `0xA5` ("entire display ON") direto ao
   controlador, que acende todos os pixels sem passar por buffer, offset,
   rotação ou biblioteca nenhuma.
4. **Páginas de teste** com o U8g2: identificação, moldura com marcadores de
   canto, xadrez de 1 px, fontes/barras e uma animação.

## Como saber qual é o controlador

SH1106 e SSD1306 diferem por um offset de 2 colunas — o SH1106 tem 132 colunas
de RAM para um painel de 128. Rodar o driver errado desloca a imagem 2 px e
deixa uma faixa de lixo numa lateral; numa tela pequena isso é sutil, mas é
degradação real.

Coloque `DRIVER_FIXO` em `-1` e o sketch passa a alternar entre os três combos,
anunciando cada troca no serial. Com `MODO_COMPARA_DRIVER` em `1`, ele mostra
só a moldura **com o nome do driver escrito na própria tela**, 8 s em cada — o
certo é aquele em que a moldura encosta nas quatro bordas e os quatro
quadradinhos de canto aparecem inteiros.

## Configuração (topo do `.ino`)

| Flag | Efeito |
|------|--------|
| `DRIVER_FIXO` | Índice em `DRIVERS[]`: `0`=SH1106 128x64, `1`=SSD1306 128x64, `2`=SSD1306 128x32. `-1` alterna entre todos |
| `MODO_COMPARA_DRIVER` | `1` = só a moldura com o nome do driver, 8 s cada |
| `MODO_PAINEL_BLINK` | `1` = ignora o U8g2 e pisca a tela inteira por comandos crus |
| `I2C_HZ` | Baixe para `100000` com cabo longo ou ruim |
| `PINS[]` | Pares SDA/SCL testados, em ordem |

## Display que não acende: como ler o resultado

| Sintoma | Conclusão |
|---------|-----------|
| Scan não acha nada em nenhum par | Elétrico: alimentação, GND comum, cabo aberto ou pull-up ausente. Nenhuma biblioteca resolve |
| Acha o endereço, mas o `0xA5` não acende a tela | O controlador está vivo e recebendo; o que falhou é o painel ou o charge pump. Trocar de biblioteca não vai adiantar |
| Acende no `0xA5`, mas o desenho sai errado | Aí sim é driver: use `MODO_COMPARA_DRIVER` para achar o certo |

O `0xA5` é o divisor de águas: como ele acende os pixels dentro do próprio
controlador, ACK em todos os comandos com a tela preta significa que o defeito
está depois do chip — nenhum código alcança isso.

A placa entrar em **reboot loop** ao ligar o módulo é outro sinal claro: a
alimentação está caindo (VCC/GND invertidos, ou alimentação puxada por um
GPIO). Desconecte na hora — insistir com o módulo energizado assim pode matar
o painel.

## Aviso

Não saia dirigindo GPIOs a esmo para "procurar" o barramento. Numa varredura
dessas a placa entra em reboot loop: GPIO16/17 são a PSRAM em módulos WROVER, e
o consumo extra derruba a alimentação. Por isso o diagnóstico daqui é passivo,
só leitura.

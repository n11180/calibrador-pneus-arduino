# Calibrador Automático de Pneus (Arduino)

Calibrador de pneus automático, no estilo dos de posto de gasolina. Você escolhe a pressão alvo, aperta **INICIAR** e o Arduino enche ou esvazia o pneu em pulsos curtos até chegar na pressão certa.

## Como funciona

1. Escolha a pressão alvo com **+** e **−** (10 a 50 psi). Segurar o botão repete o ajuste. O alvo fica salvo na EEPROM.
2. Aperte **INICIAR**.
3. O ciclo enche (ou esvazia) em pulsos curtos, fecha as válvulas, espera 700 ms e mede de novo. A medida só vale com o fluxo parado, porque durante o fluxo o sensor lê mais alto que a pressão real do pneu.
4. Os pulsos são proporcionais ao erro: longos longe do alvo e curtos perto dele, para não ultrapassar.
5. Ao chegar no alvo (±0,5 psi), o buzzer apita duas vezes.

Controles:
- **INICIAR** durante o ciclo cancela.
- **+** e **−** juntos alternam entre PSI e BAR.

## Componentes

| Qtd | Item | Observação |
|----|------|------------|
| 1 | Arduino Uno ou Nano | |
| 1 | Sensor de pressão 0,5–4,5 V, 0–100 psi | Transdutor automotivo de 3 fios |
| 1 | LCD 16x2 com módulo I2C | Endereço 0x27 (ou 0x3F) |
| 3 | Botões (push button) | |
| 3 | Módulos de relé | Compressor e duas válvulas |
| 1 | Compressor de ar | Tensão conforme o modelo, com fonte adequada |
| 2 | Válvulas solenoide normalmente fechadas | Enchimento e descarga, com classe de pressão adequada |
| 1 | Buzzer ativo | |
| 1 | Válvula de alívio mecânica | Obrigatória, veja a seção de segurança |
| 1 | Fonte para o compressor e as válvulas | Separada da alimentação do Arduino |

## Esquema de ligação

| Componente | Pino do Arduino |
|-----------|-----------------|
| Sensor de pressão (sinal) | A0 |
| LCD I2C (SDA / SCL) | A4 / A5 |
| Botão + | D2 (outro lado no GND) |
| Botão − | D3 (outro lado no GND) |
| Botão INICIAR | D4 (outro lado no GND) |
| Relé do compressor | D5 |
| Relé da válvula de enchimento | D6 |
| Relé da válvula de descarga | D7 |
| Buzzer | D8 |

Os botões usam `INPUT_PULLUP`, então não precisam de resistor externo.

Sensor de 3 fios: vermelho em 5 V, preto em GND, e o fio de sinal em A0.
Confira as cores no datasheet do seu modelo.

```
                    Arduino Uno / Nano
                  +--------------------+
 Sensor sinal ----| A0             D2  |---- Botão +      --- GND
 LCD SDA ---------| A4             D3  |---- Botão −      --- GND
 LCD SCL ---------| A5             D4  |---- Botão INICIAR --- GND
                  |                D5  |---- Relé compressor
                  |                D6  |---- Relé válvula enchimento
                  |                D7  |---- Relé válvula descarga
                  |                D8  |---- Buzzer
                  | 5V / GND           |---- Sensor, LCD e módulos de relé
                  +--------------------+
```

### Circuito pneumático

```
Compressor -> [válvula de alívio] -> [válvula de enchimento] -+-> mangueira / pneu
                                                              |
                                          [sensor de pressão] +
                                                              |
                                          [válvula de descarga] -> atmosfera
```

O sensor fica na linha que vai para o pneu, depois da válvula de enchimento.

## Software

1. Instale a biblioteca **LiquidCrystal I2C** (Frank de Brabander) pelo Gerenciador de Bibliotecas da Arduino IDE.
2. Abra `calibrador_pneus.ino` e ajuste, se precisar:
   - `RELE_ATIVO_BAIXO`: `true` para a maioria dos módulos de relé, `false` se o seu liga com nível alto.
   - `SENSOR_MAX_PSI`, `SENSOR_V_MIN` e `SENSOR_V_MAX`: de acordo com o seu sensor.
   - O endereço do LCD (`0x27`), se o seu for `0x3F`.
3. Carregue no Arduino.

## Segurança

Este projeto envolve ar comprimido. Cuidado com a montagem.

- Instale uma **válvula de alívio mecânica** no circuito, ajustada acima da pressão máxima desejada. O software sozinho não protege um sistema pressurizado.
- Use válvulas, conexões e mangueiras com classe de pressão adequada.
- O sketch desliga tudo e mostra a falha no LCD se:
  - a pressão passar de 60 psi;
  - a tensão do sensor sair da faixa (por exemplo, fio solto);
  - o ciclo passar de 4 minutos.
- Alimente o compressor e as válvulas por uma fonte separada, com fusível, e ligue só os módulos de relé ao Arduino.

> Este código ainda não foi testado em hardware. Teste primeiro sem o pneu, com um reservatório pequeno e a válvula de alívio instalada.

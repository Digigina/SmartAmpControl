/****************************************************************************************
	This Software driver based on the DIY 
    "RelaiXedPassive -- audio attenuator" project form 
    Jos van Eijndhoven, The Netherlands
    For hardware description visit his website: https://www.joseijndhoven.nl/relaxedpassive/

    I decided not to use his software implementation on an PIC18F25J50-I/SO and instead 
    implement the functionality on a Raspberry Pi Pico (RP2350) using C++ and the Pico SDK.
    The advantage of this is that the Pico has a lot more resources and can be programmed in C++ 
    which is much more comfortable than the PIC18F25J50-I/SO assembly language.
    For time ciritical operation like the IR signal decoding, the RP2350 has a PIO (Programmable Input/Output) 
    which can be programmed to handle the IR signal decoding in hardware and thus relieve the CPU from this task.

    The step encoder is read via I2C using the Adafruit Rotary Encoder QT module. 
    The volume and channel switching is done via a MCP23017 I2C port expander which controls the relays 
    for volume and channel selection. The current consumption is measured via a shunt resistor 
    and read via the ADC of the RP2350.
    This is also an advantage of the Pico an make the project more sutable for tube amplifiers.
    The quitescent current of a tube amplifier can be displayed at the same display as the volume and channel information.

    The Relaixed firmware is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The Relaixed firmware is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this firmware.  If not, see <http://www.gnu.org/licenses/>.
****************************************************************************************/


#include "GpioControl.h"

constexpr uint8_t ADR_GPIOA = 0x12;
constexpr uint8_t ADR_GPIOB = 0x13;
constexpr uint8_t ADR_DIRA = 0x00;
constexpr uint8_t ADR_DIRB = 0x01;

constexpr uint8_t VOL_MASK = 0x7F; // on port GPB
constexpr uint8_t CHA_MASK = 0x0F; // on port GPA
constexpr uint8_t K1_MASK  = 0x40; // on port GPB (Heater Relay)
constexpr uint8_t K2_MASK  = 0xC0; // on port GPA (HV Relay -> inverted due to two DRV777DE in series) 



GpioControl::GpioControl(i2c_inst_t* i2c_inst, uint8_t i2c_adr) : m_i2cInst(i2c_inst), m_i2cAdr(i2c_adr)
{
    m_curVol = 0;
    m_curCha = 1;
    m_updateCB = nullptr;
}

void GpioControl::init(void (*updateCB)())
{
    bool result;
    uint8_t init_cmd[] = {ADR_DIRA, 0x00, 0x00};
    // select on-chip register addr 0;
    // IODIRA = 0 (all output)
    // IODIRB = 0 (all output)

    m_updateCB = updateCB;

    result = i2c_write_blocking(m_i2cInst, m_i2cAdr, init_cmd, 2, false);
    if(result == false)
        printf("initialization of MCP23017 failed \n");
    init_cmd[0] = ADR_DIRB;
    result = i2c_write_blocking(m_i2cInst, m_i2cAdr, init_cmd, 2, false);
    if(result == false)
        printf("initialization of MCP23017 failed \n");
}

void GpioControl::setVolume(uint8_t newVol)
{
    if(newVol < 64)
    {
        m_curVol = newVol;
    }
    updateRegister();
    // signal any menue node that volume has changed, so it can update the display
    if(m_updateCB)
        m_updateCB();

}
void GpioControl::setChannel(uint8_t newCha)
{
    if(newCha > 4)
        newCha = 1;
    else if(newCha < 1)
        newCha = 4;
    if(newCha != m_curCha)
    {
        m_curCha = newCha;
        // write new channel to MCP23017
        updateRegister();
        // signal any menue node that channel has changed, so it can update the display
        if(m_updateCB)
            m_updateCB();
    }
}

void GpioControl::switchHeater(bool on)
{
    if(on)
        m_gpioPortB &= ~K1_MASK; // switch on heater relay (because relay is switched on by low signal)
    else
        m_gpioPortB |= K1_MASK; // switch off heater relay

    uint8_t cmd_buffer[2];
    cmd_buffer[0] = ADR_GPIOB;
    cmd_buffer[1] = m_gpioPortB;
    i2c_write_blocking(m_i2cInst, m_i2cAdr, cmd_buffer, 2, false);
}

void GpioControl::switchHV(bool on)
{
    if(on)
        m_gpioPortA |= K2_MASK; // switch on HV relay
    else
        m_gpioPortA &= ~K2_MASK; // switch off HV relay

    uint8_t cmd_buffer[2];
    cmd_buffer[0] = ADR_GPIOA;
    cmd_buffer[1] = m_gpioPortA;
    i2c_write_blocking(m_i2cInst, m_i2cAdr, cmd_buffer, 2, false);
}

//===========================================================================================
// Description
// calculate the MCP device bit pattern for port A and B based ob volume and channel settings
// update the port via i2c if necessary
// return: none
//===========================================================================================
void GpioControl::updateRegister()
{
    uint8_t mcpPortA;
    uint8_t mcpPortB;
    uint8_t cmd_buffer[4];
    uint8_t channel;

    // if volume is zero, disable input
    if(m_curVol == 0)
        channel = 0;
    else
        channel = m_curCha;
    
    // calculatate bit pattern for volume control on port B
    // volume relais are driven by DRV777DE
    // because DRV777 inverts the signal and relais switches on low signal, no invertion is needed
	mcpPortB = m_curVol & VOL_MASK | m_gpioPortB & K2_MASK; // set volume bits and set all other bits to 1 (high) to disable relais
    if(mcpPortB != m_gpioPortB)
    {
        cmd_buffer[0] = ADR_GPIOB;
        cmd_buffer[1] = mcpPortB;
        i2c_write_blocking(m_i2cInst, m_i2cAdr, cmd_buffer, 2, false);
        m_gpioPortB = mcpPortB;
    }

    // calculate bit pattern for channel selection
    // because realais needs low signal to switch, invertion is needed
    if(channel == 0)
        mcpPortA = CHA_MASK;
    else
        mcpPortA = ~(1 << (channel-1));  

    mcpPortA = m_gpioPortA & K2_MASK | mcpPortA & CHA_MASK; // set channel bits and set all other bits to 1 (high) to disable relais
    if(mcpPortA != m_gpioPortA)
    {
        cmd_buffer[0] = ADR_GPIOA;
        cmd_buffer[1] = mcpPortA;
        i2c_write_blocking(m_i2cInst, m_i2cAdr, cmd_buffer, 2, false);
        m_gpioPortA = mcpPortA;
    }
   
//     // test routine
//     uint8_t test_input = m_curVol;
//     if(test_input < 7)
//     {
//         mcpPortB = 1 << m_curVol;
//         cmd_buffer[0] = ADR_GPIOB;
//         cmd_buffer[1] = mcpPortB;
//         i2c_write_blocking(m_i2cInst, m_i2cAdr, cmd_buffer, 2, false);
//     }
//     else if(test_input >= 10 && test_input < 15)
//     {
//         test_input %= 10;
//         mcpPortA = 1 << test_input;
//         mcpPortA = ~mcpPortA;
//         cmd_buffer[0] = ADR_GPIOA;
//         cmd_buffer[1] = mcpPortA;
//         i2c_write_blocking(m_i2cInst, m_i2cAdr, cmd_buffer, 2, false);
//    }        
 }

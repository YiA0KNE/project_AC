#include "bitmap.h"
#include "PmodOLEDrgb.h"
#include "sleep.h"
#include "xil_cache.h"
#include "xparameters.h"
#include "xgpio.h"
#include "xuartlite_l.h"

#define XPAR_PMODOLEDRGB_0_AXI_LITE_GPIO_BASEADDR 0x80000
#define XPAR_PMODOLEDRGB_0_AXI_LITE_SPI_BASEADDR 0x100000
#define SWITCH_GPIO_BASEADDR XPAR_XGPIO_0_BASEADDR
#define LED_GPIO_BASEADDR XPAR_XGPIO_1_BASEADDR // New base address for the LEDs
#define UART_BASEADDR XPAR_XUARTLITE_0_BASEADDR

void DemoInitialize();
void DemoRun();
void DemoCleanup();
void EnableCaches();
void DisableCaches();
void ApplyFilter(u8* active_base_image, u8 switch_state);

PmodOLEDrgb oledrgb;
XGpio switches; // Handles dip switches and buttons
XGpio leds;     // Handles the 4 normal LEDs

#define NUM_PIXELS (96 * 64)
#define BYTES_PER_IMAGE (NUM_PIXELS * 2)

u16 base_image_1[NUM_PIXELS];     
u16 base_image_2[NUM_PIXELS];
u16 base_image_3[NUM_PIXELS];
u16 base_image_4[NUM_PIXELS];
u16 filtered_image[NUM_PIXELS]; 

int main(void) {
   DemoInitialize();
   DemoRun();
   DemoCleanup();
   return 0;
}

void DemoInitialize() {
   EnableCaches();
   
   OLEDrgb_begin(&oledrgb, XPAR_PMODOLEDRGB_0_AXI_LITE_GPIO_BASEADDR,
         XPAR_PMODOLEDRGB_0_AXI_LITE_SPI_BASEADDR);

   // Initialize Switches & Buttons (axi_gpio_0)
   XGpio_Initialize(&switches, SWITCH_GPIO_BASEADDR);
   XGpio_SetDataDirection(&switches, 1, 0xFFFFFFFF); // Ch 1 Inputs (Switches)
   XGpio_SetDataDirection(&switches, 2, 0xFFFFFFFF); // Ch 2 Inputs (Buttons)

   // Initialize LEDs (axi_gpio_1)
   XGpio_Initialize(&leds, LED_GPIO_BASEADDR);
   XGpio_SetDataDirection(&leds, 1, 0x00000000); // Ch 1 Outputs (led_4bits)
   
   // Turn off all LEDs to start
   XGpio_DiscreteWrite(&leds, 1, 0x00); 
}

void ApplyFilter(u8* active_base_image, u8 switch_state) {
    u8* filtered_bytes = (u8*)filtered_image;

    for (int i = 0; i < NUM_PIXELS; i++) {
        
        int x = i % 96;
        
        u8 high = active_base_image[i*2];
        u8 low  = active_base_image[i*2 + 1];
        u16 pixel = (high << 8) | low;

        u8 r = (pixel >> 11) & 0x1F;
        u8 g = (pixel >> 5)  & 0x3F;
        u8 b = pixel         & 0x1F;

        u8 luma_c = ((r << 3) + (g << 2) + (b << 3)) / 3; 
        u8 luma_l = luma_c;
        u8 luma_r = luma_c;

        if (switch_state & 0x08) {
            int offset = 5; 

            if (x >= offset) {
                u8 h_left = active_base_image[(i - offset) * 2];
                u8 l_left = active_base_image[(i - offset) * 2 + 1];
                u16 p_left = (h_left << 8) | l_left;
                
                r = (p_left >> 11) & 0x1F;
                u8 gl = (p_left >> 5) & 0x3F;
                u8 bl = p_left & 0x1F;
                luma_l = ((r << 3) + (gl << 2) + (bl << 3)) / 3;
            }
            
            if (x < 96 - offset) {
                u8 h_right = active_base_image[(i + offset) * 2];
                u8 l_right = active_base_image[(i + offset) * 2 + 1];
                u16 p_right = (h_right << 8) | l_right;
                
                u8 rr = (p_right >> 11) & 0x1F;
                u8 gr = (p_right >> 5) & 0x3F;
                b = p_right & 0x1F;
                luma_r = ((rr << 3) + (gr << 2) + (b << 3)) / 3;
            }
        }

        if (switch_state & 0x01) { 
            r = luma_l >> 3; 
            g = luma_c >> 2; 
            b = luma_r >> 3;
        }

        if (switch_state & 0x02) {
            if (luma_c > 127) {
                r = 31; g = 63; b = 31;
            } else {
                r = 0; g = 0; b = 0;
            }
        }

        if (switch_state & 0x04) { 
            r = 31 - r; 
            g = 63 - g; 
            b = 31 - b;
        }

        u16 new_pixel = (r << 11) | (g << 5) | b;
        
        filtered_bytes[i*2] = (new_pixel >> 8) & 0xFF;
        filtered_bytes[i*2 + 1] = new_pixel & 0xFF;
    }
}

void DemoRun() {
   u8* rx_buf_1 = (u8*)base_image_1; 
   u8* rx_buf_2 = (u8*)base_image_2; 
   u8* rx_buf_3 = (u8*)base_image_3; 
   u8* rx_buf_4 = (u8*)base_image_4; 
   
   u32 bytes_received = 0;
   u32 total_bytes_needed = BYTES_PER_IMAGE * 4; 
   
   u8 current_switch_state = 0;
   u8 last_switch_state = 255; 
   
   u8 current_button_state = 0;
   u8 active_image_index = 1; 
   u8 last_image_index = 0;

   u8 images_ready = 0; 

   OLEDrgb_SetCursor(&oledrgb, 1, 1);
   OLEDrgb_SetFontColor(&oledrgb, OLEDrgb_BuildRGB(255, 255, 255));
   OLEDrgb_PutString(&oledrgb, "Waiting for");
   OLEDrgb_SetCursor(&oledrgb, 1, 3);
   OLEDrgb_PutString(&oledrgb, "4 Images...");

   while (1) {
       // --- UART RECEIVER ---
       if (!XUartLite_IsReceiveEmpty(UART_BASEADDR)) {
           u8 rx_byte = XUartLite_ReadReg(UART_BASEADDR, XUL_RX_FIFO_OFFSET);
           
           if (bytes_received < BYTES_PER_IMAGE) {
               rx_buf_1[bytes_received] = rx_byte;
           } else if (bytes_received < BYTES_PER_IMAGE * 2) {
               rx_buf_2[bytes_received - BYTES_PER_IMAGE] = rx_byte;
           } else if (bytes_received < BYTES_PER_IMAGE * 3) {
               rx_buf_3[bytes_received - (BYTES_PER_IMAGE * 2)] = rx_byte;
           } else {
               rx_buf_4[bytes_received - (BYTES_PER_IMAGE * 3)] = rx_byte;
           }
           
           bytes_received++;

           if (bytes_received >= total_bytes_needed) {
               bytes_received = 0;
               images_ready = 1;  
               last_switch_state = 255; 
           }
       }

       // --- IMAGE PROCESSING & DISPLAY ---
       if (images_ready) {
           current_switch_state = XGpio_DiscreteRead(&switches, 1);
           current_button_state = XGpio_DiscreteRead(&switches, 2);

           if (current_button_state & 0x01) {
               active_image_index = 1;
           } else if (current_button_state & 0x02) {
               active_image_index = 2;
           } else if (current_button_state & 0x04) {
               active_image_index = 3;
           } else if (current_button_state & 0x08) {
               active_image_index = 4;
           }

           // Only redraw if a switch was flipped or a new image button was pressed
           if ((current_switch_state != last_switch_state) || (active_image_index != last_image_index)) {
               
               u8* target_image;
               if (active_image_index == 1) target_image = rx_buf_1;
               else if (active_image_index == 2) target_image = rx_buf_2;
               else if (active_image_index == 3) target_image = rx_buf_3;
               else target_image = rx_buf_4;
               
               ApplyFilter(target_image, current_switch_state);
               OLEDrgb_DrawBitmap(&oledrgb, 0, 0, 95, 63, (u8*)filtered_image);
               
               // Update the physical LEDs to match the active image
               // Bitwise shift: 1 << 0 = 0x01 (LED0), 1 << 1 = 0x02 (LED1), etc.
               XGpio_DiscreteWrite(&leds, 1, 1 << (active_image_index - 1));
               
               last_switch_state = current_switch_state;
               last_image_index = active_image_index;
           }
       }
   }
}

void DemoCleanup() { DisableCaches(); }
void EnableCaches() {
#ifdef __MICROBLAZE__
#ifdef XPAR_MICROBLAZE_USE_ICACHE
   Xil_ICacheEnable();
#endif
#ifdef XPAR_MICROBLAZE_USE_DCACHE
   Xil_DCacheEnable();
#endif
#endif
}
void DisableCaches() {
#ifdef __MICROBLAZE__
#ifdef XPAR_MICROBLAZE_USE_DCACHE
   Xil_DCacheDisable();
#endif
#ifdef XPAR_MICROBLAZE_USE_ICACHE
   Xil_ICacheDisable();
#endif
#endif
}
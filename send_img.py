import serial
import time
from PIL import Image

SERIAL_PORT = '/dev/ttyUSB1' 
BAUD_RATE = 115200

def process_image(file_path):
    img = Image.open(file_path).convert('RGB').resize((96, 64))
    img_bytes = []
    for y in range(64):
        for x in range(96):
            r, g, b = img.getpixel((x, y))
            val = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
            img_bytes.append((val >> 8) & 0xFF)
            img_bytes.append(val & 0xFF)
    return img_bytes

def send_images(img1, img2, img3, img4):
    try:
        bytes_1 = process_image(img1)
        bytes_2 = process_image(img2)
        bytes_3 = process_image(img3)
        bytes_4 = process_image(img4)
        
        all_bytes = bytes_1 + bytes_2 + bytes_3 + bytes_4

        with serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=1) as ser:
            print(f"Sending {len(all_bytes)} bytes (4 images) to {SERIAL_PORT}...")
            time.sleep(1) 
            
            chunk_size = 16 
            for i in range(0, len(all_bytes), chunk_size):
                chunk = bytearray(all_bytes[i:i+chunk_size])
                ser.write(chunk)
                time.sleep(0.002) 
                
            print("Done! Use Buttons 0, 1, 2, and 3 to swap images.")

    except Exception as e:
        print(f"Error: {e}")

if __name__ == "__main__":
    # Put your 4 image filenames here
    send_images("poza1.jpg", "poza2.jpg", "poza3.jpg", "poza4.jpg")

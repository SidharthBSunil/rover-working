import cv2
import socket
import threading
import time
from queue import Queue
from ultralytics import YOLO

# -------------------------
# CONFIGURATION
# -------------------------
# Ensure this IP matches the one shown in the ESP32 Serial Monitor
UDP_IP_ESP32 = "10.196.229.251" 
UDP_PORT_ESP32 = 8888           
UDP_PORT_LAPTOP = 5005          

# Camera stream URLs
CAM1_URL = "http://10.196.229.101:81/stream"
CAM2_URL = "http://10.196.229.153:81/stream"

# Load the YOLO model (Ensure 'best.pt' is in the 'models' folder)
try:
    model = YOLO("models/best.pt").to("cuda")
    print("Model loaded successfully on CUDA.")
except Exception as e:
    print(f"Error loading model: {e}")
    exit()

# -------------------------
# GLOBAL STATE
# -------------------------
frame_queue = Queue(maxsize=1)
active_cam = 1        
cam_start_time = None 
is_moving = False     

# -------------------------
# UDP NETWORK FUNCTIONS
# -------------------------
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.bind(("0.0.0.0", UDP_PORT_LAPTOP))
sock.setblocking(False) # Prevent script from hanging on receive

def send_udp(cmd):
    """Sends movement command to ESP32."""
    try:
        sock.sendto(cmd.encode(), (UDP_IP_ESP32, UDP_PORT_ESP32))
        print(f"[ACTION] Command sent: {cmd}")
    except Exception as e:
        print(f"UDP Send Error: {e}")

def listen_esp32():
    """Listener thread for RFID signals from ESP32."""
    global active_cam
    print(f"Listening for ESP32 on port {UDP_PORT_LAPTOP}...")
    while True:
        try:
            data, _ = sock.recvfrom(1024)
            checkpoint = data.decode().strip()
            if checkpoint == "1":
                active_cam = 2
                print("--- Reached Post 1: Switching to Camera 2 ---")
            elif checkpoint == "2":
                active_cam = 1
                print("--- Reached Post 2: Switching to Camera 1 ---")
        except BlockingIOError:
            time.sleep(0.01)
        except Exception as e:
            print(f"UDP Listener Error: {e}")

# Start the background listener
threading.Thread(target=listen_esp32, daemon=True).start()

# -------------------------
# CAMERA WORKER THREAD
# -------------------------
def camera_worker(url, cam_id):
    cap = cv2.VideoCapture(url)
    while True:
        ret, frame = cap.read()
        if not ret:
            print(f"Warning: Lost connection to Cam {cam_id}. Retrying...")
            cap.release()
            time.sleep(2)
            cap = cv2.VideoCapture(url)
            continue
        
        # Only queue frames for the active camera to save CPU/GPU
        if cam_id == active_cam:
            if not frame_queue.empty():
                try: frame_queue.get_nowait()
                except: pass
            frame_queue.put(frame)

threading.Thread(target=camera_worker, args=(CAM1_URL, 1), daemon=True).start()
threading.Thread(target=camera_worker, args=(CAM2_URL, 2), daemon=True).start()

# -------------------------
# MAIN EXECUTION LOOP
# -------------------------
print("System Initialized. Searching for humans...")

try:
    while True:
        if frame_queue.empty():
            continue

        frame = frame_queue.get()
        results = model(frame, conf=0.4, device="cuda", verbose=False)[0]
        
        human_detected = False
        for box in results.boxes:
            if model.names[int(box.cls)] == "human":
                human_detected = True
                # Visual feedback on screen
                x1, y1, x2, y2 = map(int, box.xyxy[0])
                cv2.rectangle(frame, (x1, y1), (x2, y2), (0, 255, 0), 2)
                cv2.putText(frame, "Human", (x1, y1-10), 
                            cv2.FONT_HERSHEY_SIMPLEX, 0.5, (0,255,0), 2)

        # Logic: 3-second delay check
        if human_detected:
            if cam_start_time is None:
                cam_start_time = time.time()
            
            if (time.time() - cam_start_time) >= 3.0 and not is_moving:
                # If Cam 1 sees a person, move toward Post 1 (led1on)
                # If Cam 2 sees a person, move toward Post 2 (led2on)
                cmd = "led1on" if active_cam == 1 else "led2on"
                send_udp(cmd)
                is_moving = True
        else:
            cam_start_time = None
            if is_moving:
                send_udp("alloff")
                is_moving = False

        # Display Frame
        cv2.putText(frame, f"Active Cam: {active_cam} | Moving: {is_moving}", 
                    (10, 30), cv2.FONT_HERSHEY_SIMPLEX, 0.7, (0, 0, 255), 2)
        cv2.imshow("Robot Vision", frame)
        
        if cv2.waitKey(1) & 0xFF == ord('q'):
            break

finally:
    send_udp("alloff")
    cv2.destroyAllWindows()
    print("System Shutdown Cleanly.")

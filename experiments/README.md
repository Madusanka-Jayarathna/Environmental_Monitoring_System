Latency (Experiment E1 — "How fast is it?")
    - Simple meaning: How long it takes to check a 60-second window of sensor data and decide if there is an anomaly. 
    - What you compare: Running the check directly on the ESP32 (measured with esp_timer on the chip) versus sending the window over the network to your FastAPI cloud endpoint (POST /inference/cloud, measured as total round-trip time). 
    - Why it matters: On-device detection stays fast and predictable (about 6.5–7.5 ms) regardless of Wi-Fi quality. Cloud calls add network delay, so when the link slows down, alerts slow down too.
    - Experiment:
        - For Edge Device : idf.py monitor --> gather reading > 30 --> calculate time between each sample and using them Mean and Deviation
        - For Cloud Server : python3 ./experiment/Scripts/cloud_latency.py --> result dumps in ./experiment/data/e1_cloud_latency.csv --> calculate Mean and Deviation


Bandwidth (Experiment E2 — "How much data does it send?")
    - Simple meaning: How many bytes (MB/hour) your ESP32 sends over MQTT. 
    - What you compare: Raw streaming (sending every single reading continuously) versus edge-filtered transmission (sending anomalies immediately, and normal readings at a much lower rate)
    - Why it matters: Remote farms often rely on weak or metered mobile connections. Sending less redundant data saves mobile data costs and reduces how hard the radio has to work.
    - Experiment: 
        - Gather raw data       : sudo tcpdump -i en0 port 1883 -w e2_raw_1hz.pcap
        - Gather filtered data  : sudo tcpdump -i en0 host 192.168.1.3 and port 1883 -w e2_filtered.pcap
        - python3 ./experiment/Scripts/e2_bandwith_calculation.py e2_raw_1hz.pcap
        - MB/hr = (total_bytes / (duration_sec / 3600)) / (1024 * 1024)
        - Reduction % = (1 - filtered_bytes / raw_bytes) * 100


Resilience (Experiment E3 — "How well does it survive bad connections?")
    - Simple meaning: Whether your system loses, scrambles, or duplicates data when Wi-Fi drops out or drops packets (simulated using Linux tc netem, e.g., 30% packet loss or long outages). 
    - What you measure:
    - Delivery ratio (%): How many of the readings recorded during the test actually made it into PostgreSQL. 
    - Recovery time (s): How long it takes the ESP32 to finish replaying its buffered readings after the connection comes back. 
    - Duplicates: Checking that no reading gets stored twice (should be 0 thanks to sequence numbers and PostgreSQL's PRIMARY KEY (node, seq)). 
    - Delay after reconnect: How long it takes replayed readings to arrive once the link returns.
    - Experiment:
        - python3 experiments/Scripts/e3_resilience.py --trials 20 --outage 300 --recovery 300
        - python3 experiments/Scripts/plot_e3.py

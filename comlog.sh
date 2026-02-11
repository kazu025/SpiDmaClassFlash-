#!/usr/bin/env bash
mkdir -p ./logs
sudo minicom -D /dev/ttyACM0 -C ./logs/w25q_read_stress_$(date +%Y%m%d_%H%M%S).log

#!/bin/bash

[ -d cmock ] || git clone -b v2.6.0 https://github.com/ThrowTheSwitch/CMock cmock
[ -d unity ] || git clone -b v2.6.0 https://github.com/ThrowTheSwitch/Unity unity

cmake . && make && ./test_runner && ./test_ds1307_esp8266 && ./test_ds1307_esp32

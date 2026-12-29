Afterburner JSON data encapsulation
JSON data exchange
Information about the heater’s operation and configuration of the Afterburner can be exchanged by
using a simple JSON formatted string.
This exchange can take place over any of the following communication links:
• websocket (port 80 or 81)legacy), for live HTML web page updates)
• Bluetooth SPP (Serial Port Protocol)
• MQTT (topics JSONout & JSONin)
• Debug serial port
The formatting employed is always a basic single level encapsulation, each name value pair (NVP)
being delimited by commas. Eg: (spaces optional)
{“Name1”:Value1, ”Name2”:Value2, ”Name3”:Value3 …… , ”NameX”:ValueX}
Names must always be within quotes.
Values may by numeric or string values (within quotes), dependent upon the Name being used. Eg:
{“TempDesired”:22}
{“IP_AP”:”192.168.4.1”}
Note that moderation is employed so only changes to any specific Name’s value will be supplied.
If a Value remains static, that NVP is not sent.
If desired, a complete update of all NVPs can be requested by sending {“Refresh”:1}
When setting new values in the Afterburner, these must be followed up with a {“NVsave”:8861}
command, otherwise they may not be written to the Afterburner’s non-volatile storage.

GPIO Port status & control
| Name   | Purpose                          |                    |
| ------ | -------------------------------- | ------------------ |
| GPin1  | Current state of digital input   | 0: open, 1:closed  |
GPin2  Simulate momentary closure of input  0: do nothing: 1 simulate closure
| GPout1  | Current state of digital output   | 0: off, 1:on  |
| ------- | --------------------------------- | ------------- |
| GPout2  | Change state of digital output    | 0: off, 1:on  |
GPanlg  Current input to the analogue input in %  Read only 0 – 100%
| GPmodeIn1  | How system reacts to a closure on  | Read only    |
| ---------- | ---------------------------------- | ------------ |
| GPmodeIn2  | digital input #1                   | "Disabled",  |
"Mom On",
“Mom Off”
"Mom On/Off",
“Hold On”,
"Ext Thermo",
“Fuel Reset”,
“Max Power”,
“Pulse Cnt”,
“Permit”,
“Inhibit”
| GPmodeOut1  | How digital output  is controlled  | Read only    |
| ----------- | ---------------------------------- | ------------ |
| GPmodeOut2  |                                    | "Disabled",  |
"Status",
"User"
“ThreshGT”,
“ThreshLT”,
“RelThreshGT”,
“RelthreshLT”,
“HeaterOn”,
“LowFuel”,
“Servo”,
“Servo2”,
“HtrRunSts”
| GPmodeAnlg  | How the system uses the analogue  | Read only    |
| ----------- | --------------------------------- | ------------ |
|             | input                             | "Disabled",  |
"Enabled",
"HeatDemand"
| GPoutThr1  | Temperature threshold for output  |     |
| ---------- | --------------------------------- | --- |
GPoutThr2
| GPoutPWM1  | Ventilation PWM drive level (Op1)  | 0-100%  |
| ---------- | ---------------------------------- | ------- |
GPoutPWM2
| PulseCount1  | Pulse count for inputs configured as  |     |
| ------------ | ------------------------------------- | --- |
| PulseCount2  | pulse counters                        |     |
| PulseScale1  | Scale factor pulses / PulseUnit       |     |
PulseScale1
PulseUnit1  String to define unit type eg “L” for a  Read Only
| PulseUnit2    | flow counter                         |            |
| ------------- | ------------------------------------ | ---------- |
| PulseMax1     | Maximum expected pulse count,        | Read Only  |
| PulseMax2     | eg tank volume                       |            |
| ExtThermStop  | Time remaining until heater will be  |            |
stopped (contact open)

Thermostat status & control
| Name        | Purpose            | Value                     |
| ----------- | ------------------ | ------------------------- |
| Thermostat  | Thermostat on/off  | 0:Fixed Hz, 1:Thermostat  |
active
| ThermostatMethod  | Thermostat method  | 0: Standard  |
| ----------------- | ------------------ | ------------ |
1: Adjustable dead band
2: Linear Hz
3: External thermostat on
digital input #2
| ThermostatWindow  | Span of control for thermostat  |     |
| ----------------- | ------------------------------- | --- |
method
ThermostatOvertemp  Cyclic suspend if > than desired  +2 - +10 Celsius
temperature
ThermostatUndertemp  Cyclic restart if < than desired  -1 - -10 Celsius
temperature
| CyclicTemp  | Temperature about which the cyclic  | Celsius  |
| ----------- | ----------------------------------- | -------- |
thresholds are based
| CyclicOff  | Cyclic suspend if > than desired  | +1.5 -> +10  |
| ---------- | --------------------------------- | ------------ |
temperature
| CyclicOn  | Cyclic restart if < than desired  | +1 -> -10  |
| --------- | --------------------------------- | ---------- |
temperature
ExtThermoTmout  Hold on period after contact opening  Max 1 hour, in seconds.
on external thermostat (digital input)
| TempDelta  | Adjust thermostat set point  | Write only Celsius  |
| ---------- | ---------------------------- | ------------------- |
TempRemote  Override hardware temperature  Write only Celsius
sensor reading with supplied value.
| StartMode  | Action to take upon start request  | 0: Always  |
| ---------- | ---------------------------------- | ---------- |
1: Deny if over set point
2: Suspend if over cyclic stop
3: Suspend if over set point
| ThermStep  | Thermostat Demand resolution  | 1: 0.5C / 1F  |
| ---------- | ----------------------------- | ------------- |
2: 1.0C / 2F

|     |     |     |
| --- | --- | --- |

Frost Mode
| Name     | Purpose                             | Value        |
| -------- | ----------------------------------- | ------------ |
| FrostOn  | Temperature below which auto start  | 0: disabled  |
|          | occurs                              | 1+ Celsius   |
FrostRise  Action to take after frost start  0: Target system thermostat
setting
>= 1 Stop after rising by
specified Celsius
<= -1 Frost thermostat target =
start – rise. (note double
negative)
FrostSoak  Action to take after reaching frost  Time to keep heater running
|     | target  | once target is reached.  |
| --- | ------- | ------------------------ |
Special case 0:
Stop for frost stop mod.
Stay running for thermostat
modes at defined target.
FrostMaxHz  Maximum power to use during frost  8-35 (ECU demand)
mode
| FrostStart  | Start of Frost Mode time window  | HH:MM -   |
| ----------- | -------------------------------- | --------- |
Make same as FrostStop to
always enable
| FrostStop  | End of Frost Mode time window  | HH:MM  |
| ---------- | ------------------------------ | ------ |
Make same as FrostStart to
always enable
FrostSensor  Sensor to use for frost mode  0: default system thermostat
|           | temperature sensing.                   | 1+ any extra sensor available.  |
| --------- | -------------------------------------- | ------------------------------- |
| FrostRun  | Heater has been started by frost mode  | Read only                       |
0: No, 1: Yes

BME-280 specific
| Name        | Purpose                         | Value   |
| ----------- | ------------------------------- | ------- |
| HumidStart  | Threshold for humidity start    | 0-100   |
| Altitude    | Derived height from barometric  | meters  |
pressure – standard atmosphere being
103.25hPa @ sea level
| Humidity  | Relative Humidity reading     | 0-100%  |
| --------- | ----------------------------- | ------- |
| Pressure  | Measured barometric pressure  | hPa     |

|     |     |     |
| --- | --- | --- |

MQTT configuration
| Name  | Purpose      | Type     | Value        |
| ----- | ------------ | -------- | ------------ |
| MEn   | Enable MQTT  | Boolean  | 0:Off 1: On  |
MOnline  Status of Afterburner’s MQTT broker  Integer  0=no connection
|          | connection                     |          | 1=connected            |
| -------- | ------------------------------ | -------- | ---------------------- |
| MHost    | Dotted IPV4 address of broker  | String   |                        |
| MPort    | Port to connect to at broker   | Integer  | Default 1883           |
| Muser    | Broker username (if required)  | String   |                        |
| MPasswd  | Broker password (if required)  | String   |                        |
| MQoS     | Quality of Service             | Integer  | 0, 1, 2 per MQTT spec  |
MTopic  Topic prefix used to ensure unique identity  String
MStsRetain  Whether broker should retain /sts topics  Boolean  0:Off 1: On

Communications information
| Name  | Purpose  | Type  | Value  |
| ----- | -------- | ----- | ------ |
IP_APSSID  SSID of Afterburner’s Soft Access Point  String  Varies
IP_AP  IP address of inbuilt Access Point  String  “192.168.4.1”
IP_APMAC  MAC address of inbuilt Access Point  String  Varies
| IP_STA     | IP address of STA connection   | String  | Varies  |
| ---------- | ------------------------------ | ------- | ------- |
| IP_STAMAC  | MAC address of STA connection  | String  | Varies  |
IP_STASSID  SSID of WiFi network’s Access Point  String  Varies
| IP_STAGATEWAY  | STA mode gateway IP address   | String   | Varies  |
| -------------- | ----------------------------- | -------- | ------- |
| IP_STARSSI     | STA received signal strength  | Integer  | dBm     |
IP_OTA  Flag indicating if MDNS OTA is enabled  Integer  0=Off, 1=On
BT_MAC  MAC address of HC-05 Bluetooth peripheral  String  Varies
UHFcode  20 bit hexadecimal UHF key fob code  Integer  Varies
received
WifiPower  Set wifi maximum transmit power   Integer  0,1,2,3,4 (min-
max)

System Information
| Name  | Purpose  | Type  | Value  |
| ----- | -------- | ----- | ------ |
DateTime  Current time (when sent, 24hr notation)  String  “D/M/YYYY HH:MM:SS”
Time12hr  Flag if clock is shown in 24/12 format  Integer  0=24hr clock, 1=AM/PM
| SysUpTime   | Time system has been running  | Integer  | Seconds          |
| ----------- | ----------------------------- | -------- | ---------------- |
| SysVer      | Build version                 | String   | Typ. “X.Y.Z”     |
| SysDate     | Build release date            | String   | “D Mmm YYYY”  *  |
| SysFreeMem  | Free system memory size       | Integer  | Bytes            |
SysRunTime  Total operating time of heater  Integer  Seconds
SysGlowTime  Total time of glow plug operation  Integer  Seconds
| SysTotalFuel  | Total fuel usage  | Float  | mL  |
| ------------- | ----------------- | ------ | --- |
SystemName  User defined name for the system.  String  Max 10 chars
Propagates across MQTT connections
especially for drop list selection.
* Mmm => Jan,Feb,Mar,Apr,May,Jun,Jul,Aug,Sep,Oct,Nov,Dec
System Control
| Name  | Purpose  | Value  |     |
| ----- | -------- | ------ | --- |
NVsave  Request Afterburner saves settings to  Write only 8861
non-volatile storage.
| Watchdog  | Optional command to arm a watchdog  | Write only               |     |
| --------- | ----------------------------------- | ------------------------ | --- |
|           | driven from the JSON stream.        | 0: disarm                |     |
|           | If the period expires before a new  | X: seconds until expiry  |     |
command arrives the Afterburner is
rebooted.
PumpPrime  Start the fuel pump, only if in standby  Write only 0: Off, 1: On
Refresh  Reset JSON moderators to force  Write only 1: do it!
update of most fields
TQuery  Request report of specific timer’s  Write only 1 - 14
| TimerRefresh  | parameters  |     |     |
| ------------- | ----------- | --- | --- |
IQuery  Request comms parameters (typ IP)  Write only 1: do it!
| SQuery  | Request system parameters  | Write only 1: do it!  |     |
| ------- | -------------------------- | --------------------- | --- |
| MQuery  | Request MQTT parameters    | Write only 1: do it!  |     |
JSONpack  Force Bluetooth feed to insert CR/LF  Write only 0: Off, 1: On
after each JSON NVP
|        |            |              |     |
| ------ | ---------- | ------------ | --- |
| SMenu  | Menu mode  | Write only   |     |
0: Standard
1: Basic
2: Sensor Node
3:GPIO Node (simulated
heater)
| Reboot  | 2 way exchange  | Must first send 0.           |     |
| ------- | --------------- | ---------------------------- | --- |
|         |                 | Afterburner sends random #.  |     |
Must send back same random
#.
AutoRefresh  Period to automatically resend most  0: disable
|     | JSON information.  | X: Seconds, period of  |     |
| --- | ------------------ | ---------------------- | --- |
automatic resend.

Temperature reporting
| Name  | Purpose  | Type  | Value  |
| ----- | -------- | ----- | ------ |
TempCurrent  Calibrated temperature from sensor(s)  Float  Celcius
| Temp2Current  | 2 & 3 only reported if sensor is fitted  |     |     |
| ------------- | ---------------------------------------- | --- | --- |
Temp3Current
Temp4Current
TempOffset  Correction applied to raw sensor value(s)  Float  Celcius
| Temp2Offset  | 2 & 3 only reported if sensor is fitted  |     |     |
| ------------ | ---------------------------------------- | --- | --- |
Temp3Offset
Temp4Offset
TempMode  Units used to display the temperature   Integer  0=°C, 1=°F
| TempType   | Type of sensor   | String  | BME-280 or  |
| ---------- | ---------------- | ------- | ----------- |
| Temp2Type  |                  |         | DS18B20     |
Temp3Type
Temp4Type
| SensorName1  | User defined name of sensor   | String  | Max 10  |
| ------------ | ----------------------------- | ------- | ------- |
| SensorName2  |                               |         | chars   |
SensorName3
SensorName4

Fundamental heater operation
| Name         | Purpose                           | Type        | Value         |
| ------------ | --------------------------------- | ----------- | ------------- |
| TempDesired  | Desired temperature **            | Integer     | **            |
| TempBody     | Temperature of the heater casing  | Integer RO  | °C            |
| Run          | Heater run/stop indication        | Integer     | 0=Off, 1=On   |
|              |                                   | String      | “on”, “heat”  |
“off”
| RunState  | Detailed run state information  | Integer RO  |     |
| --------- | ------------------------------- | ----------- | --- |
RunString  String that describes the detailed run state  String RO
| ErrorState  | Error state of heater  | Integer RO  |     |
| ----------- | ---------------------- | ----------- | --- |
ErrorString  String that describes error state of heater  String RO
PumpFixed  Demanded fixed Hz setting, derived from  Float RO  **
TempDesired
| PumpActual    | Present rate fuel is being pumped  | Float RO    | Hz     |
| ------------- | ---------------------------------- | ----------- | ------ |
| FanRPM        | Present fan RPM                    | Integer RO  | RPM    |
| FanVoltage    | Present fan voltage                | Float RO    | Volts  |
| InputVoltage  | Input voltage to heater unit       | Float RO    | Volts  |
GlowVoltage  Present voltage across glow plug  Float RO  Volts
GlowCurrent  Present current through glow plug  Float RO  Amps
BluewireStat  State of communications line to heater  String
PumpCount  Accumulated number of pump cycles (fuel gauge)  Integer  Send 0 to
reset
| FuelAlarm  | Summary of fuel tank usage  | Integer  | 0: OK  |
| ---------- | --------------------------- | -------- | ------ |
1: Warning
2: Empty

** TempDesired is truly used to set the “heat demand” upon the heater.
If using a thermostat mode, it specifies the temperature directly in °C.
If NOT using a thermostat mode, it is used by the heater to define the fixed pump rate, fed back via
PumpFixed.
Description of RunState
The heater advertises a state machine index that reveals the operation phases especially during start
and stop.
RunState 0-8 are genuine values reported by the heater.
RunStates 9-12 are generated by the Afterburner, especially to indicate the states added within the
firmware to allow cyclic mode (heater is stopped and started according to temperature).
RunState 9 is a logical separation of the two distinct events when the heater first heats the glow
plug, then a minute later starts the fuel pump.
RunState RunString Purpose
enumeration
0, 1 " Stopped/Ready ", Heater is in standby state, ready to start
2 "Igniting..." Glow plug is at full temperature, fuel delivery started
3 "Ignition retry pause" A pause period should a start fail to occur
4 "Ignited" Heater has sensed a burn chamber temp increase
5 "Running" Heater is now under user control
6 "Stopping" User has requested the heater to stop (transient state)
7 "Shutting down" Heater is slowing fuel, glow plug is on
8 "Cooling" Heater is solely using fan to cool the heater to < 55°C
9 "Heating glow plug" interpreted state - actually RunState 2, pump stopped!
10 "Suspended" interpreted state - cyclic mode has suspended heater
11 "Suspending..." interpreted state - cyclic mode is suspending heater
12 "Suspend cooling" interpreted state - cyclic mode is suspending heater

Description of ErrorState
ErrorState ErrorString Purpose
enumeration
0,1 “E-00: OK” No error (1 = No error when running)
2 "E-01: Low voltage" ECU Input voltage is below the minimum.
3 "E-02: High voltage" ECU Input voltage is above the maximum.
4 "E-03: Glow plug fault" A glow plug fault has occurred.
5 "E-04: Pump fault" An electrical problem exists with the fuel pump.
6 "E-05: Overheat" The heater has over heated and been shutdown.
7 "E-06: Motor fault" The ECU is unable to maintain correct RPM.
8 "E-07: No heater comms" No communications to heater ECU.
9 "E-08: Flame out" The ECU has sensed the body has dropped below 65°C
10 "E-09: Temp sense" ECU has detected a problem with the body
temperature sensor
11 "E-10: Ignition fail" Heater failed 2 automatic start attempts
12 "E-11: Failed 1st ignite" Heater failed the first automatic start.
13 “E-12: Excess fuel Estimated fuel usage has exceeded user defined limit.
shutdown”
14 “E-13: Low voltage cutout” ECU input voltage has remained below defined
threshold for longer than defined period.
15 “E-14: Body Sensor failure” The Afterburner has detected an unexpected ECU
transition to cooling state, typically associated with a
faulty body sensor (from standby)
16 “E:15: Crazy Pump” The Afterburner has detected the ECU advertising a
ridiculous pump speed and has forced a shutdown.

Heater Tuning
| Name     | Purpose                             | Type        | Value  |
| -------- | ----------------------------------- | ----------- | ------ |
| TempMin  | Lowest temperature setting          | Integer RO  | 8      |
| TempMax  | Highest temperature setting         | Integer RO  | 35     |
| FanMin   | FAN RPM for lowest heating power    | Integer     | RPM    |
| FanMax   | FAN RPM for highest heating power   | Integer     | RPM    |
FanSensor  Fan feedback divisor (SN-1/ SN-2)  Integer  1=SN-1,
2=SN=2
| PumpMin  | Pump rate for lowest heating power    | Float  | Hz  |
| -------- | ------------------------------------- | ------ | --- |
| PumpMax  | Pump rate for highest heating power   | Float  | Hz  |
| pMin0    | Predefined alternate tuning sets (4)  | Float  | Hz  |
| pMin1    | Minimum pump                          |        |     |
pMin2
pMin3
| pMax0  | Predefined alternate tuning sets (4)  | Float  | Hz  |
| ------ | ------------------------------------- | ------ | --- |
| pMax1  | Maximum pump                          |        |     |
pMax2
pMax3
| fMin0  | Predefined alternate tuning sets (4)  | Integer  | RPM  |
| ------ | ------------------------------------- | -------- | ---- |
| fMin1  | Minimum fan                           |          |      |
fMin2
fMin3
| fMax0  | Predefined alternate tuning sets (4)  | Integer  | RPM  |
| ------ | ------------------------------------- | -------- | ---- |
| fMax1  | Maximum fan                           |          |      |
fMax2
fMax3
| altitude0  | Predefined alternate tuning sets (4)        | Integer  |     |
| ---------- | ------------------------------------------- | -------- | --- |
| altitude1  | User specified numeric, typically altitude  |          |     |
| altitude2  | Human prompt ONLY                           |          |     |
altitude3
PumpCal  Calibration factor to convert PumpCount to  Float  typ. 0.022mL
litres
FuelUnits  Preferred presentation units for fuel usage  Integer  0: litres
1: US Gallon
2: UK Gallon
SystemVoltage  Define nominal heater operating voltage  Float  12/24
LowVoltCutout  Threshold for low voltage shutdown  Float  Volts *
(unloaded)
LowVoltHoldoff  Time voltage must remain below Low Voltage  Integer  Seconds
Threshold before faulting
MaxUserPower  Upper power demand limit  Integer  MinLimit-35
Value as required by ECU, typ.35
| MinUserPower  | Lower power demand limit  | Integer  | 8-MaxLimit  |
| ------------- | ------------------------- | -------- | ----------- |
Value as required by ECU, typ. 8
* Low voltage cutout is compensated for glow plug current, threshold is lowered by 0.1V/A

Altitude Compensation
| Name          | Purpose                             | Type     | Value    |
| ------------- | ----------------------------------- | -------- | -------- |
| AltitudeMode  | Mode of Altitude correction.        | Integer  | 0: Off   |
|               | (Auto only available with BME280).  |          | 1: Auto  |
2: Manual
AltitudeMinPump  Minimum allowed pump after correction  Float  Hz
calculation .
AltitudeQuanta  Step size used for altitude quantisation prior to  Integer  Metres
|     | correction calculation.  |     | 100-600  |
| --- | ------------------------ | --- | -------- |
(~300’-
2000’)
AltitudeDecline  Declination of nominal fuel rate per 300m  Float  Percentage
|     | (~1000’)  |     | 0%-8%  |
| --- | --------- | --- | ------ |
AltitudeHeight  User defined height or quantised height used for  Integer  Metres
correction calculation

Timers
Name Purpose Type Value
Awake Delayed heater start. Integer Seconds
Snooze Delayed heater stop. Integer Seconds
TimerStart ID HH:MM String ID HH:MM
Each field is an Integer for TimerID (1-14), and
time of day
TimerStop ID HH:MM String ID HH:MM
Each field is an Integer for TimerID (1-14), and
time of day
TimerDays Integer for TimerID (1-14), and String ID list
None or
Next or
Mon,Tue,Wed,Thu,Fri,Sat,Sun
TimerRepeat Timer repeat status String ID val
Integer for TimerID (1-14), and value:
0: One shot,
1: Repeat
TimerTemp Temperature timer should use String ID value
Integer for TimerID (1-14), and value:
0: system thermostat,
+ve specific temperature,
-ve specific Fixed Hz (as ECU demand, -8 -> -35)
TimerMode Integer for TimerID (1-14), and a bit field as an String ID bitfield
integer decimal:
[1..0] operation mode
00: Interval timer
01: Start only timer
10: Stop only timer
11: Temperature only timer
[3..2] GPIO mode
00: no action
01: Activate GPIO output #1
(GPIO Op1 must be User Output Mode to work)
01: Activate GPIO output #2
(GPIO Op2 must be User Output Mode to work)
11: no action
"""Every registry setting of the port, for a fresh HP Elite x3 image.

FIRST is written before Windows starts for the first time. AFTER is written once Windows has found its devices:
those keys do not exist before, or Windows sets them itself during the first start.
"""
from uuid import UUID

from hive import BINARY, DWORD, EXPAND, MULTI, SZ

CS = 'ControlSet001\\'
SERVICES, ENUM, POWER = CS + 'Services\\', CS + 'Enum\\', CS + 'Control\\Power\\'
DRIVERS = '\\SystemRoot\\System32\\drivers\\'
DB = 'DriverDatabase\\'
NO_CONTAINER = '{00000000-0000-0000-FFFF-FFFFFFFFFFFF}'


def dwords(path, **values):
    return [(path, name, DWORD, value) for name, value in values.items()]


def driver(name, title, critical=1):
    path = SERVICES + name
    return dwords(path, Type=1, Start=3, ErrorControl=critical) + [
        (path, 'ImagePath', EXPAND, DRIVERS + name + '.sys'), (path, 'DisplayName', SZ, title)]


def device(path, service, ids, group, title=None, **more):
    path = ENUM + path
    out = [(path, 'HardwareID', MULTI, ids), (path, 'Service', SZ, service), (path, 'ClassGUID', SZ, group)]
    if title:
        out += [(path, 'DeviceDesc', SZ, title), (path, 'Mfg', SZ, 'OnePlus')]
    if path.startswith(ENUM + 'ROOT'):
        out += [(path, 'ContainerID', SZ, NO_CONTAINER)] + dwords(path, Capabilities=0)
    return out + dwords(path, ConfigFlags=0, **more)


def acpi(name):
    return ['ACPI\\VEN_%s&DEV_%s' % (name[:4], name[4:]), 'ACPI\\' + name, '*' + name]


# ---- power and standby; belongs to boot/grand_master_v3 and patchers/qcpep_op3 ----
# A driver with Start = 0 is started by the boot loader, and that refuses changed drivers: blue screen, restart, no log.
PEP = dict(
    DisableIdleCallbacks=0, DisableCpuVdd=0xF0, DisableL2Ret=0, DisableL2Collapse=0,
    DisableCCI=5,                                              # another value resets the phone in standby
    DisableCXO=0, DisableVddMin=1, DisableBWMonBusDCVS=1, DisableAVS=1, DisableLMHIntensityRead=1,
    DisableTransientResponse=1, DisableCpuRet=0xFF, DisableL2GDHS=3, EnableProcessorManagement=1, DisablePCE=0)
QCPEP = dwords(SERVICES + 'qcpep', Start=3) + dwords(SERVICES + 'qcpep\\Parameters', **PEP)
# Windows copies the values of its driver database over the service when it installs the device during the first start.
FIRST_INSTALL = dwords(DB + 'DriverPackages\\qcpep8996.inf_arm_06d5538240e794ac\\Configurations\\Pep_Device.NT\\'
                       'Services\\qcpep\\Parameters', **PEP)
STANDBY = dwords(
    POWER[:-1], DripsWatchdogTimeout=0, DripsWatchdogAction=0, PdcCsEntryShellTimeout=0, PdcCsEntryPlmTimeout=0,
    PdcCsEntryLowPowerTimeout=0, PdcCsEntryResiliencyNotificationTimeout=0, PdcCsEntryAction=0, WatchdogWorkOrderTimeout=0
) + dwords(CS + 'Control\\Session Manager\\Power', WatchdogSleepTimeout=0, WatchdogResumeTimeout=0) + dwords(
    SERVICES + 'storufs\\Parameters\\Device', LinkTimeout=1) + dwords(CS + 'Control\\PnP\\Pci', ASPMOptOut=1)

# on battery like on the charger: with HP's values the phone froze after unplugging
PLANS = [
    (POWER + 'PowerSettings\\%s\\DefaultPowerSchemeValues\\%s' % (setting, plan), name, DWORD, value)
    for setting, value in (
        ('0012ee47-9041-4b5d-9b77-535fba8b1442\\80e3c60e-bb94-4ad8-bbe0-0d3195efc663', 0),           # disk burst
        ('19cbb8fa-5279-450e-9fac-8a3d5fedd0c1\\12bbebe6-58d6-4636-95bb-3217ef867c1a', 0),           # Wi-Fi power saving
        ('2e601130-5351-4d9d-8e04-252966bad054\\3166bc41-7e98-4e03-b34e-ec0f5f2b218e', 0xFFFFFFFF),  # execution required
        ('501a4d13-42af-4429-9fd1-a8218c268e20\\ee12f906-d277-404b-b6da-e5fa1a576df5', 0),           # PCIe ASPM
        ('54533251-82be-4824-96c1-47b60b740d00\\94d3a615-a899-4ac5-ae2b-e4d8f634367f', 1))           # cooling
    for plan in ('381b4222-f694-41f0-9685-ff5bb260df2e', 'a1841308-3541-4fab-bc81-f71556f20b4a')
    for name in ('AcSettingIndex', 'DcSettingIndex')]

# ---- own drivers ----
OWN = (
    driver('op3touch', 'OnePlus 3 touch, keys and slider')
    + device('ACPI\\OP3T0001\\0', 'op3touch', acpi('OP3T0001'), '{745a17a0-74d3-11d0-b6fe-00a0c90f57da}')
    + driver('op3batt', 'OnePlus 3 battery')
    + device('ROOT\\OP3BATT\\0000', 'op3batt', ['ROOT\\OP3BATT'], '{72631e54-78a4-11d0-bcf7-00aa00b7b32a}', 'OnePlus 3 battery')
    + driver('op3usbc', 'OnePlus 3 USB accessories', 0)
    + device('ROOT\\OP3USBC\\0000', 'op3usbc', ['ROOT\\OP3USBC'], '{4d36e97d-e325-11ce-bfc1-08002be10318}',
             'OnePlus 3 USB accessories')
    + [(SERVICES + 'hwnhaptics', 'ImagePath', EXPAND, DRIVERS + 'op3haptics.sys')]
    + dwords(CS + 'Control\\usb', RoleSwitchMode=2)             # start as a USB device; op3usbc changes it when needed
    + dwords(CS + 'Control\\GraphicsDrivers\\BasicDisplay', DisableBasicDisplayFallback=0)     # a picture until the GPU runs
)

# ---- modem, sound, trusted apps, NFC, Bluetooth ----
REMOTEFS = (DB + 'DriverPackages\\qcremotefs.wp8996.inf_arm_01d303c4d86a7f7d\\Configurations\\REMOTEFS_Device.NT\\'
            'Services\\QCREMOTEFS')
NFC = DB + 'DriverPackages\\nxppn547.inf_arm_f34fc46ca99607eb\\Configurations\\NXPPN547_HWID.NT\\Device'
NFC_SIGNATURE = '{0330504f-544e-0220-0800-001920000001}'
# the OnePlus TrustZone refuses HP's copy protection apps, the graphics driver only needs their entries
TREE = 'QcTrEE\\Parameters\\SecureServices\\'
TREE_DB = DB + 'DriverPackages\\qctree8996.inf_arm_8d5bfaac7e6de3c6\\Configurations\\QcTrEE.NT\\Services\\'
HP_APPS = [s for app in ('{D08CBE90-96EA-4031-9EBD-DA11FC8A8319}', '{F4637010-03C3-42CD-B932-B48ADF3A6A54}',
                         '{F5AEA618-0649-49F4-81EF-F2E0F9EAFFCC}')
           for place in (SERVICES, TREE_DB) for s in dwords(place + TREE + app, LoadApp=0)]
HARDWARE = (
    # the modem keeps its data in files on PLAT; the modem partitions of the phone are never written
    dwords(SERVICES + 'QCREMOTEFS', FileBased=1) + dwords(REMOTEFS, FileBased=1)
    + dwords(SERVICES + 'QcTrEE', Start=3) + dwords(SERVICES + 'qcpmic', Start=3) + dwords(SERVICES + 'cnghwassist', Start=4)
    + dwords(SERVICES + 'QCAUD\\TopologyHandsetMic\\Device0\\DeviceConfig', ChannelAllocation=1)
    + dwords(SERVICES + 'QCAUD\\TopologyMicIn\\Device0\\DeviceConfig', ChannelAllocation=1)
    + dwords(SERVICES + 'QCAUD\\TopologySpeaker\\Device0\\DeviceConfig', ChannelAllocation=1, DeviceId=15, SampleBitLength=16)
    # never let Windows load HP's firmware into the NFC chip
    + dwords(NFC, SkipFirmwareDownload=1) + dwords(NFC + '\\MSNfcI2C547', HWFailedAttempts=0)
    + [(NFC, 'EEPROMWrittenSignature', SZ, NFC_SIGNATURE), (NFC + '\\MSNfcI2C547', 'EEPROMWrittenSignature', SZ, NFC_SIGNATURE)]
)

# ---- Windows Hello ----
FINGER = ENUM + 'ACPI\\OP3F1020\\0'
SENSOR = FINGER + '\\Device Parameters\\WinBio\\Configurations'
HELLO = (
    driver('op3fpcwbdi', 'OnePlus 3 fingerprint sensor')
    + device('ACPI\\OP3F1020\\0', 'op3fpcwbdi', acpi('OP3F1020'), '{53d29ef7-377c-4d14-864b-eb3a85769359}',
             'OnePlus 3 fingerprint sensor', DeviceCharacteristics=0x100, Exclusive=1)
    + [(FINGER, 'Class', SZ, 'Biometric'),
       (SENSOR, 'DefaultConfiguration', SZ, '0'),
       (SENSOR + '\\0', 'DatabaseId', SZ, 'DB192749-088D-2130-03F0-E6129F1E2BEA'),
       (SENSOR + '\\0', 'SensorAdapterBinary', SZ, 'FpcSensorAdapter.dll'),
       (SENSOR + '\\0', 'EngineAdapterBinary', SZ, 'FpcEngineAdapter.dll'),
       (SENSOR + '\\0', 'StorageAdapterBinary', SZ, 'WinBioStorageAdapter.DLL')]
    + dwords(SENSOR + '\\0', SensorMode=2, SystemSensor=1)
    + dwords(SERVICES + 'WbioSrvc', Start=2)
    + dwords(SERVICES + 'WbioSrvc\\Service Providers\\Iris', BiometricType=0)       # HP's iris camera is not there
)

# ---- HP services without hardware, telemetry ----
OFF = [s for name in ('hpiris', 'HPOEMNativeService', 'SystemHPToolSvc', 'TelRepSvc', 'TelWatSvc', 'DiagTrack',
                      'FlightingService', 'DiagnosticSvc')
       for s in dwords(SERVICES + name, Start=4)]

# ---- name on USB and on the network; PhoneManufacturer stays HP, apps depend on it. Windows Update looks at PhoneModelName:
# with "Elite x3" it sends the system updates of the HP ----
TARGET = 'Platform\\DeviceTargetingInfo'
NAME = dwords(CS + 'Control\\USBFN', idVendor=0x2A70, idProduct=0xF0CA) + [
    (CS + 'Control\\USBFN', 'ManufacturerString', SZ, 'OnePlus'), (CS + 'Control\\USBFN', 'ProductString', SZ, 'OnePlus 3'),
    (TARGET, 'PhoneFriendlyName', SZ, 'OnePlus 3'), (TARGET, 'PhoneModelName', SZ, '3'),
    (TARGET, 'PhoneManufacturerDisplayName', SZ, 'OnePlus'),
    (CS + 'Control\\ComputerName\\ComputerName', 'ComputerName', SZ, 'OnePlus 3'),
    (CS + 'Control\\ComputerName\\ActiveComputerName', 'ComputerName', SZ, 'OnePlus 3')]

SYSTEM_FIRST = QCPEP + FIRST_INSTALL + HP_APPS + STANDBY + PLANS + OWN + HARDWARE + HELLO + OFF + NAME

LED = 'Microsoft\\Shell\\Nocontrol\\LedAlert'
CELLULAR = 'Microsoft\\Cellular\\MVSettings\\IMSISpecific\\Default\\CellUX'
OOBE = 'Microsoft\\Shell\\OOBE'
# Second lock against system updates (the first is PhoneModelName): they would replace the changed drivers, and while they
# download the phone does not power off. Apps from the Store are updated on another way.
UPDATES = (dwords('Policies\\Microsoft\\Windows\\WindowsUpdate\\AU', NoAutoUpdate=1)
           + dwords('Microsoft\\PolicyManager\\current\\device\\Update', AllowAutoUpdate=5, AllowAutoUpdate_ProviderSet=1))
SOFTWARE_FIRST = UPDATES + (
    dwords('QCOM\\Drivers\\DXKMD\\MiniPort\\PanelOverride', Width=1080, Height=1920)
    + dwords('Microsoft\\Shell\\NavigationBar', SoftwareModeEnabled=0)                  # the phone has real keys
    + dwords('Microsoft\\Windows\\CurrentVersion\\DirectManipulation', Prediction=1)
    + dwords('Microsoft\\Windows\\CurrentVersion\\AutoRotation', Enable=1, LastOrientation=0, SensorPresent=1)
    + dwords('Microsoft\\Shell\\USB', DisableUsbControlPanel=0)
    + dwords(CELLULAR, HideHighestSpeed4GOnly=0, HideHighestSpeed3GOnly=0, HideHighestSpeed4G3GOnly=0)
    + dwords(LED, LedHwAvailable=1, InstanceId=0, State=2, Intensity=100, Period=2000, Dutycycle=60, Cyclecount=0xFFFFFFFF)
    + [(LED, 'HardwareId', SZ, 'ACPI\\QCOM24A3')]
    + [(OOBE, name, SZ, '') for name in ('CustomOOBEGuid', 'CustomOOBEPartnerName', 'CustomOOBETaskName',
                                         'CustomOOBETocTaskName')]                       # HP registration page
)

WIFI = dict(D3ColdSupported=1, PcieL1ssConfig=0, PcieL1RestoreWAR=0, wowEnable=1, gAOACSupported=1, IdlePowerSave=1)
HOST = ENUM + 'URS\\VEN_QCOM&DEV_24B6&HOST\\3&3a032228&0&0\\Device Parameters\\WDF'


def after_first_start(hive):
    """The first start creates the keys of the devices."""
    for path, name, kind, value in QCPEP + STANDBY + NAME + dwords(HOST, IdleInWorkingState=0):       # setup sets HP's name back
        hive.set(path, name, kind, value)
    wifi, network = 0, CS + 'Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}'
    for number in hive.keys(network):
        for name, _, data in hive.values(network + '\\' + number):
            if name.upper() == 'MATCHINGDEVICEID' and 'VEN_168C&DEV_003E' in data.decode('utf-16le').upper():
                for setting in dwords(network + '\\' + number, **WIFI):
                    hive.set(*setting)
                wifi += 1
    if not wifi:
        return False
    for device, values in (('VEN_17CB&DEV_0104', dict(ASPMOptOut=1)),
                           ('VEN_168C&DEV_003E', dict(D3ColdSupported=1, IoNotRequired=1, ASPMOptOut=1))):
        for name in hive.keys(ENUM + 'PCI'):
            if name.upper().startswith(device):
                for instance in hive.keys(ENUM + 'PCI\\' + name):
                    path = ENUM + 'PCI\\%s\\%s\\Device Parameters\\e5b3b5ac-9725-4f78-963f-03dfb1d828c7' % (name, instance)
                    if device.startswith('VEN_17CB'):
                        hive.remove(path, 'D3ColdSupported')    # it would keep the port on until its driver allows it
                    for setting in dwords(path, **values):
                        hive.set(*setting)
    return True


def volumes(hive):
    """C:\\Data, C:\\DPP and C:\\MMOS lead to partitions with HP's numbers; make_op3_w10m_gpt.py gives them others.

    Without this Windows cannot open them, AccountProvSvc cannot create the accounts and restarts the phone again and again.
    """
    for hp, op3 in (('0a0f6733-1e38-415f-bb6b-438b79bbf613', '77771010-1111-4444-8888-000000000001'),      # Data
                    ('052c2aa5-0375-4a98-b0a2-1289c0f06209', '543c031a-4cb6-4897-affe-4b485768a8ad'),      # PLAT
                    ('27a47557-8243-4c8e-9d30-846844c29c52', '21686148-6449-6e6f-744e-656564454649')):     # MMOS
        found = [name for name, _, data in hive.values('MountedDevices') if data == b'DMIO:ID:' + UUID(hp).bytes_le]
        assert found, 'unexpected MountedDevices'
        for name in found:
            hive.set('MountedDevices', name, BINARY, b'DMIO:ID:' + UUID(op3).bytes_le)


def started_by_loader(hive):
    """File names of the drivers the boot loader starts itself. None of them may be changed."""
    names = set()
    for service in hive.keys(SERVICES[:-1]):
        values = {name.upper(): data for name, _, data in hive.values(SERVICES + service)}
        if values.get('START') == bytes(4) and 'IMAGEPATH' in values:
            names.add(values['IMAGEPATH'].decode('utf-16le').rstrip('\0').lower().rsplit('\\', 1)[-1])
    return names


def flash_drives(hive):
    """Flash drives that announce themselves as UASP get the ordinary USB storage driver; Windows has no other."""
    ids, one, two = DB + 'DeviceIds\\USB\\', 'Class_08&SubClass_06&Prot_50', 'Class_08&SubClass_06&Prot_62'
    for path in (ids, DB + 'DriverPackages\\usbstor.inf_arm_40c6bbb6f9e44a60\\Descriptors\\USB\\'):
        for name, kind, data in hive.values(path + one):
            hive.set(path + two, name, kind, data)


def boot_menu(hive):
    """BCD: start drivers without a Microsoft signature."""
    for element in ('16000048', '16000049'):
        hive.set('Objects\\{7619dcc9-fafe-11d9-b411-000476eba25f}\\Elements\\' + element, 'Element', BINARY, b'\1')

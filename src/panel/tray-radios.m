#import <CoreWLAN/CoreWLAN.h>
#import <IOBluetooth/IOBluetooth.h>

#include "../menubar/wifi-level.h"
#include "tray-radios.h"

@interface MAK4TrayRadios : NSObject <CWEventDelegate>
@property(nonatomic) TrayRadioChanged wifi, bluetooth;
@property(nonatomic) void *context;
- (void)start;
- (void)stop;
@end

static MAK4TrayRadios *radios;

@implementation MAK4TrayRadios {
	CWWiFiClient *_client;
	NSArray *_powerObservers;
	IOBluetoothUserNotification *_connect;
	NSMutableDictionary<NSString *, IOBluetoothUserNotification *> *_links;
}

- (void)reportWifi:(long)rssi powered:(BOOL)powered
{
	self.wifi(mak4_wifi_icon(powered ? mak4_wifi_level(rssi) : -2), self.context);
}

- (void)readWifi
{
	CWInterface *interface = _client.interface;
	[self reportWifi:interface.rssiValue powered:interface.powerOn];
}

- (void)wifiChanged
{
	dispatch_async(dispatch_get_main_queue(), ^{
		if (radios == self) [self readWifi];
	});
}

- (void)powerStateDidChangeForWiFiInterfaceWithName:(NSString *)name { (void)name; [self wifiChanged]; }
- (void)linkDidChangeForWiFiInterfaceWithName:(NSString *)name { (void)name; [self wifiChanged]; }

- (void)linkQualityDidChangeForWiFiInterfaceWithName:(NSString *)name
    rssi:(NSInteger)rssi transmitRate:(double)rate
{
	(void)rate;
	dispatch_async(dispatch_get_main_queue(), ^{
		if (radios != self) return;
		CWInterface *interface = self->_client.interface;
		if ([name isEqualToString:interface.interfaceName])
			[self reportWifi:rssi powered:interface.powerOn];
	});
}

- (void)reportBluetooth
{
	const char *icon = "network-bluetooth-inactive";
	if (IOBluetoothHostController.defaultController.powerState == kBluetoothHCIPowerStateON)
		icon = _links.count ? "network-bluetooth-activated" : "network-bluetooth";
	self.bluetooth(icon, self.context);
}

- (void)watchDevice:(IOBluetoothDevice *)device
{
	NSString *address = device.addressString;
	IOBluetoothUserNotification *link;
	if (!address || _links[address] || !device.isConnected)
		return;
	if ((link = [device registerForDisconnectNotification:self selector:@selector(disconnected:device:)]))
		_links[address] = link;
}

- (void)connected:(IOBluetoothUserNotification *)note device:(IOBluetoothDevice *)device
{
	(void)note;
	dispatch_async(dispatch_get_main_queue(), ^{
		if (radios == self) { [self watchDevice:device]; [self reportBluetooth]; }
	});
}

- (void)disconnected:(IOBluetoothUserNotification *)note device:(IOBluetoothDevice *)device
{
	dispatch_async(dispatch_get_main_queue(), ^{
		NSString *address = device.addressString;
		if (radios != self || !address || self->_links[address] != note)
			return;
		[note unregister];
		[self->_links removeObjectForKey:address];
		[self watchDevice:device];
		[self reportBluetooth];
	});
}

- (void)start
{
	NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
	NSMutableArray *observers = [NSMutableArray new];
	__weak MAK4TrayRadios *weak = self;

	_client = [CWWiFiClient new];
	_client.delegate = self;
	for (NSNumber *ev in @[@(CWEventTypePowerDidChange), @(CWEventTypeLinkDidChange),
	    @(CWEventTypeLinkQualityDidChange)])
		[_client startMonitoringEventWithType:(CWEventType)ev.integerValue error:NULL];
	[self readWifi];

	_links = [NSMutableDictionary new];
	_connect = [IOBluetoothDevice registerForConnectNotifications:self
	    selector:@selector(connected:device:)];
	for (IOBluetoothDevice *device in IOBluetoothDevice.pairedDevices)
		[self watchDevice:device];
	for (NSString *name in @[IOBluetoothHostControllerPoweredOnNotification,
	    IOBluetoothHostControllerPoweredOffNotification])
		[observers addObject:[center addObserverForName:name object:nil
		    queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
			(void)n; [weak reportBluetooth];
		}]];
	_powerObservers = observers;
	[self reportBluetooth];
}

- (void)stop
{
	for (id o in _powerObservers) [NSNotificationCenter.defaultCenter removeObserver:o];
	[_connect unregister];
	for (IOBluetoothUserNotification *l in _links.allValues) [l unregister];
	_client.delegate = nil;
	[_client stopMonitoringAllEventsAndReturnError:NULL];
}
@end

void
tray_radios_start(TrayRadioChanged wifi, TrayRadioChanged bluetooth, void *context)
{
	tray_radios_stop();
	radios = [MAK4TrayRadios new];
	radios.wifi = wifi;
	radios.bluetooth = bluetooth;
	radios.context = context;
	[radios start];
}

void
tray_radios_stop(void)
{
	MAK4TrayRadios *old = radios;
	radios = nil;
	[old stop];
}

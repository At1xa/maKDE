#import <CoreWLAN/CoreWLAN.h>
#import <IOBluetooth/IOBluetooth.h>

#include "../menubar/wifi-level.h"
#include "tray-radios.h"

@interface MAK4TrayRadios : NSObject <CWEventDelegate>
@property(nonatomic) TrayRadioChanged wifi;
@property(nonatomic) TrayRadioChanged bluetooth;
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
	self.wifi(mak4_wifi_icon(powered ? mak4_wifi_level(rssi) : -2),
	    self.context);
}

- (void)readWifi
{
	CWInterface *interface = _client.interface;

	[self reportWifi:interface.rssiValue powered:interface.powerOn];
}

- (void)wifiChanged
{
	dispatch_async(dispatch_get_main_queue(), ^{
		if (radios == self)
			[self readWifi];
	});
}

- (void)powerStateDidChangeForWiFiInterfaceWithName:(NSString *)name
{
	(void)name;
	[self wifiChanged];
}

- (void)linkDidChangeForWiFiInterfaceWithName:(NSString *)name
{
	(void)name;
	[self wifiChanged];
}

- (void)linkQualityDidChangeForWiFiInterfaceWithName:(NSString *)name
    rssi:(NSInteger)rssi transmitRate:(double)rate
{
	(void)rate;
	dispatch_async(dispatch_get_main_queue(), ^{
		CWInterface *interface;

		if (radios != self)
			return;
		interface = self->_client.interface;
		if ([name isEqualToString:interface.interfaceName])
			[self reportWifi:rssi powered:interface.powerOn];
	});
}

- (void)reportBluetooth
{
	const char *icon = "network-bluetooth-inactive";

	if (IOBluetoothHostController.defaultController.powerState ==
	    kBluetoothHCIPowerStateON)
		icon = _links.count ? "network-bluetooth-activated" :
		    "network-bluetooth";
	self.bluetooth(icon, self.context);
}

- (void)watchDevice:(IOBluetoothDevice *)device
{
	NSString *address = device.addressString;
	IOBluetoothUserNotification *link;

	if (!address || _links[address] || !device.isConnected)
		return;
	link = [device registerForDisconnectNotification:self
	    selector:@selector(disconnected:device:)];
	if (link)
		_links[address] = link;
}

- (void)connected:(IOBluetoothUserNotification *)note
    device:(IOBluetoothDevice *)device
{
	(void)note;
	dispatch_async(dispatch_get_main_queue(), ^{
		if (radios == self) {
			[self watchDevice:device];
			[self reportBluetooth];
		}
	});
}

- (void)disconnected:(IOBluetoothUserNotification *)note
    device:(IOBluetoothDevice *)device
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
	[_client startMonitoringEventWithType:CWEventTypePowerDidChange
	    error:NULL];
	[_client startMonitoringEventWithType:CWEventTypeLinkDidChange
	    error:NULL];
	[_client startMonitoringEventWithType:CWEventTypeLinkQualityDidChange
	    error:NULL];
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
			(void)n;
			[weak reportBluetooth];
		}]];
	_powerObservers = observers;
	[self reportBluetooth];
}

- (void)stop
{
	for (id observer in _powerObservers)
		[NSNotificationCenter.defaultCenter removeObserver:observer];
	[_connect unregister];
	for (IOBluetoothUserNotification *link in _links.allValues)
		[link unregister];
	_client.delegate = nil;
	[_client stopMonitoringAllEventsAndReturnError:NULL];
}
@end

void
tray_radios_start(TrayRadioChanged wifi, TrayRadioChanged bluetooth,
    void *context)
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

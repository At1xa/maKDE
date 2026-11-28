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

- (void)reportWifi:(long)rssi powered:(BOOL)powered {
	self.wifi(mak4_wifi_icon(powered ? mak4_wifi_level(rssi) : -2), self.context);
}
- (void)readWifi { CWInterface *i = _client.interface; [self reportWifi:i.rssiValue powered:i.powerOn]; }
- (void)wifiChanged { dispatch_async(dispatch_get_main_queue(), ^{ if (radios == self) [self readWifi]; }); }
- (void)powerStateDidChangeForWiFiInterfaceWithName:(NSString *)name { (void)name; [self wifiChanged]; }
- (void)linkDidChangeForWiFiInterfaceWithName:(NSString *)name { (void)name; [self wifiChanged]; }
- (void)linkQualityDidChangeForWiFiInterfaceWithName:(NSString *)name rssi:(NSInteger)rssi transmitRate:(double)rate {
	(void)rate;
	dispatch_async(dispatch_get_main_queue(), ^{
		if (radios != self) return;
		CWInterface *i = self->_client.interface;
		if ([name isEqualToString:i.interfaceName]) [self reportWifi:rssi powered:i.powerOn];
	});
}

- (void)reportBluetooth {
	const char *icon = "network-bluetooth-inactive";
	if (IOBluetoothHostController.defaultController.powerState == kBluetoothHCIPowerStateON)
		icon = _links.count ? "network-bluetooth-activated" : "network-bluetooth";
	self.bluetooth(icon, self.context);
}

- (void)watchDevice:(IOBluetoothDevice *)dev {
	NSString *addr = dev.addressString;
	IOBluetoothUserNotification *link;
	if (!addr || _links[addr] || !dev.isConnected) return;
	if ((link = [dev registerForDisconnectNotification:self selector:@selector(disconnected:device:)])) _links[addr] = link;
}

- (void)connected:(IOBluetoothUserNotification *)note device:(IOBluetoothDevice *)dev {
	(void)note;
	dispatch_async(dispatch_get_main_queue(), ^{ if (radios == self) { [self watchDevice:dev]; [self reportBluetooth]; } });
}

- (void)disconnected:(IOBluetoothUserNotification *)note device:(IOBluetoothDevice *)dev {
	dispatch_async(dispatch_get_main_queue(), ^{
		NSString *addr = dev.addressString;
		if (radios != self || !addr || self->_links[addr] != note) return;
		[note unregister]; [self->_links removeObjectForKey:addr]; [self watchDevice:dev]; [self reportBluetooth];
	});
}

- (void)start {
	NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
	NSMutableArray *obs = [NSMutableArray new];
	__weak MAK4TrayRadios *weak = self;

	_client = [CWWiFiClient new]; _client.delegate = self;
	for (NSNumber *ev in @[@(CWEventTypePowerDidChange), @(CWEventTypeLinkDidChange), @(CWEventTypeLinkQualityDidChange)])
		[_client startMonitoringEventWithType:(CWEventType)ev.integerValue error:NULL];
	[self readWifi];
	_links = [NSMutableDictionary new];
	_connect = [IOBluetoothDevice registerForConnectNotifications:self selector:@selector(connected:device:)];
	for (IOBluetoothDevice *dev in IOBluetoothDevice.pairedDevices) [self watchDevice:dev];
	for (NSString *name in @[IOBluetoothHostControllerPoweredOnNotification, IOBluetoothHostControllerPoweredOffNotification])
		[obs addObject:[center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue
		    usingBlock:^(NSNotification *n) { (void)n; [weak reportBluetooth]; }]];
	_powerObservers = obs;
	[self reportBluetooth];
}

- (void)stop {
	for (id o in _powerObservers) [NSNotificationCenter.defaultCenter removeObserver:o];
	[_connect unregister];
	for (IOBluetoothUserNotification *l in _links.allValues) [l unregister];
	_client.delegate = nil;
	[_client stopMonitoringAllEventsAndReturnError:NULL];
}
@end

void tray_radios_start(TrayRadioChanged wifi, TrayRadioChanged bluetooth, void *context) {
	tray_radios_stop();
	radios = [MAK4TrayRadios new];
	radios.wifi = wifi; radios.bluetooth = bluetooth; radios.context = context;
	[radios start];
}

void tray_radios_stop(void) { MAK4TrayRadios *old = radios; radios = nil; [old stop]; }

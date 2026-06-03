#import "dock-badges.hpp"
#include <unistd.h>
#include <signal.h>

@implementation MAK4DockBadges {
 NSString *_daemon,*_service;
 NSTask *_task;
 dispatch_semaphore_t _exited;
 NSMutableData *_pending;
 // pid -> @[pidVersion, label]: an event for an older incarnation of a reused
 // pid never removes the newer process's badge.
 NSMutableDictionary<NSNumber *,NSArray *> *_owners;
 NSUInteger _generation;
}
- (instancetype)initWithDaemon:(NSString *)path service:(NSString *)service {
 if((self=[super init])){_daemon=[path copy];_service=[service copy];_pending=[NSMutableData new];_owners=[NSMutableDictionary new];}
 return self;
}
- (BOOL)running{return _task.running;}
- (NSDictionary<NSNumber *,NSString *> *)badges {
 NSMutableDictionary *labels=[NSMutableDictionary dictionaryWithCapacity:_owners.count];
 [_owners enumerateKeysAndObjectsUsingBlock:^(NSNumber *pid,NSArray *owner,BOOL *){labels[pid]=owner[1];}];
 return labels;
}
- (void)publish{if(self.changed)self.changed(self.badges);}
- (void)receive:(NSData *)line {
 NSAssert(NSThread.isMainThread,@"Badges run on the main thread");
 id event=[NSJSONSerialization JSONObjectWithData:line options:0 error:nil];
 if(![event isKindOfClass:NSDictionary.class])return;
 NSNumber *pid=event[@"pid"],*version=event[@"pidVersion"];NSString *kind=event[@"event"];id label=event[@"label"];
 if(![pid isKindOfClass:NSNumber.class] || pid.intValue<=0 || ![version isKindOfClass:NSNumber.class] || ![kind isKindOfClass:NSString.class])return;
 NSArray *current=_owners[pid];
 if([kind isEqual:@"set"] && [label isKindOfClass:NSString.class]){
  NSArray *next=@[version,label];if([current isEqual:next])return;
  _owners[pid]=next;
 }
 else if([kind isEqual:@"clear"] || [kind isEqual:@"exit"]){
  if(!current || ![current[0] isEqual:version])return;
  [_owners removeObjectForKey:pid];
 }
 else return;
 [self publish];
}
- (void)consume:(NSData *)data {
 [_pending appendData:data];
 NSUInteger offset=0,generation=_generation;
 NSData *newline=[NSData dataWithBytes:"\n" length:1];
 for(;;){
  NSRange end=[_pending rangeOfData:newline options:0 range:NSMakeRange(offset,_pending.length-offset)];
  if(end.location==NSNotFound)break;
  NSData *line=[_pending subdataWithRange:NSMakeRange(offset,end.location-offset)];
  offset=end.location+1;
  [self receive:line];
  if(_generation!=generation)return;
 }
 if(offset)[_pending replaceBytesInRange:NSMakeRange(0,offset) withBytes:nullptr length:0];
 // The daemon's lines are short; an unterminated flood is not a badge.
 if(_pending.length>64*1024)_pending.length=0;
}
- (BOOL)start:(NSError **)error {
 NSAssert(NSThread.isMainThread,@"Badges run on the main thread");
 if(_task.running)return YES;
 if(_task)[self stop];
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:_daemon];task.arguments=@[_service];
 NSMutableDictionary *environment=[NSProcessInfo.processInfo.environment mutableCopy];
 environment[@"MAK4_DOCK_PARENT_PID"]=[NSString stringWithFormat:@"%d",getpid()]; // the daemon exits with us
 task.environment=environment;
 NSPipe *output=[NSPipe pipe];task.standardOutput=output;task.standardInput=NSFileHandle.fileHandleWithNullDevice;
 NSUInteger generation=++_generation;__weak MAK4DockBadges *weak=self;
 output.fileHandleForReading.readabilityHandler=^(NSFileHandle *handle){
  NSData *data=handle.availableData;
  if(!data.length){handle.readabilityHandler=nil;return;}
  dispatch_async(dispatch_get_main_queue(),^{MAK4DockBadges *owner=weak;if(owner && owner->_generation==generation)[owner consume:data];});
 };
 dispatch_semaphore_t exited=dispatch_semaphore_create(0);
 task.terminationHandler=^(NSTask *ended){
  int status=ended.terminationStatus;
  // Signal before scheduling main-thread cleanup: stop runs on that thread.
  dispatch_semaphore_signal(exited);
  dispatch_async(dispatch_get_main_queue(),^{
   MAK4DockBadges *owner=weak;if(!owner || owner->_generation!=generation)return;
   fprintf(stderr,"Panel badges: mak4-dockd exited (%d); badges cleared\n",status);
   owner->_task=nil;owner->_pending.length=0;
   if(owner->_owners.count){[owner->_owners removeAllObjects];[owner publish];}
  });
 };
 if(![task launchAndReturnError:error]){output.fileHandleForReading.readabilityHandler=nil;return NO;}
 _task=task;_exited=exited;return YES;
}
- (void)stop {
 NSAssert(NSThread.isMainThread,@"Badges run on the main thread");
 ++_generation;
 NSTask *task=_task;
 ((NSPipe *)task.standardOutput).fileHandleForReading.readabilityHandler=nil;
 // Finish releasing the receive right before another start claims the name.
 // Bound shutdown even if a child is wedged; only this NSTask's child is killed.
 if(task.running){
  [task terminate];
  if(dispatch_semaphore_wait(_exited,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC)) && task.running){
   kill(task.processIdentifier,SIGKILL);
   dispatch_semaphore_wait(_exited,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC));
  }
 }
 _task=nil;_exited=nil;_pending.length=0;
 if(_owners.count){[_owners removeAllObjects];[self publish];}
}
- (void)dealloc{if(_task.running)[_task terminate];((NSPipe *)_task.standardOutput).fileHandleForReading.readabilityHandler=nil;}
@end

// T733: minimal PKDServer stand-in so pkd can load without Apple's PlugInKitDaemon
// binary (missing from this device's system volume).  Every selector is resolved
// dynamically to a stub that returns 0.
typedef signed char BOOL;
typedef struct objc_class *Class;
typedef struct objc_selector *SEL;
typedef void (*IMP)(void);

extern BOOL class_addMethod(Class cls, SEL name, IMP imp, const char *types);
extern Class object_getClass(id obj);

@interface NSObject
+ (BOOL)resolveInstanceMethod:(SEL)sel;
+ (BOOL)resolveClassMethod:(SEL)sel;
@end

static long t733_pkd_stub_imp(void)
{
	return 0;
}

__attribute__((visibility("default")))
@interface PKDServer : NSObject
@end

@implementation PKDServer
+ (BOOL)resolveInstanceMethod:(SEL)sel
{
	return class_addMethod(self, sel, (IMP)t733_pkd_stub_imp, "@@:");
}
+ (BOOL)resolveClassMethod:(SEL)sel
{
	return class_addMethod(object_getClass((id)self), sel, (IMP)t733_pkd_stub_imp, "@@:");
}
@end

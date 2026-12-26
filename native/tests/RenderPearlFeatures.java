import com.mojang.renderpearl.backend.vulkan.init.FeatureSet;
import org.lwjgl.system.MemoryStack;
import org.lwjgl.vulkan.*;
import java.lang.foreign.*;
import java.lang.reflect.Field;
import static java.lang.foreign.ValueLayout.*;
import static org.lwjgl.vulkan.VK12.*;

// Run with the project's Minecraft client, LWJGL and compiled client classes.
class RenderPearlFeatures {
    public static void main(String[] args) throws Throwable {
        var mixin = Class.forName("com.rdna4boost.mixin.client.MixinVulkanFeatureSets");
        try (var stack = MemoryStack.stackPush(); var arena = Arena.ofConfined()) {
            var chain = VkPhysicalDeviceFeatures2.calloc(stack).sType$Default();
            FeatureSet lag = null;
            for (Field f : mixin.getDeclaredFields()) {
                if (f.getType() != FeatureSet.class) continue;
                f.setAccessible(true);
                var set = (FeatureSet)f.get(null);
                if (set.extensions().contains("VK_AMD_anti_lag")) lag = set;
                for (var bit : set.features()) {
                    bit.set(chain, true, stack);
                    if (!bit.get(chain)) throw new AssertionError(bit);
                }
            }
            if (lag == null || lag.features().size() != 1 ||
                    !lag.features().iterator().next().name().equals("antiLag")) throw new AssertionError();
            System.out.println("[P1] RenderPearl optional feature chain PASSED");

            var app = VkApplicationInfo.calloc(stack).sType$Default().apiVersion(VK_API_VERSION_1_2);
            var ci = VkInstanceCreateInfo.calloc(stack).sType$Default().pApplicationInfo(app);
            var out = stack.mallocPointer(1);
            if (vkCreateInstance(ci, null, out) != VK_SUCCESS) throw new AssertionError();
            var instance = new VkInstance(out.get(0), ci);
            try {
                var count = stack.ints(0);
                vkEnumeratePhysicalDevices(instance, count, null);
                var devices = stack.mallocPointer(count.get(0));
                vkEnumeratePhysicalDevices(instance, count, devices);
                for (int i = 0; i < devices.remaining(); ++i) {
                    var gpu = new VkPhysicalDevice(devices.get(i), instance);
                    var props = VkPhysicalDeviceProperties.calloc(stack);
                    vkGetPhysicalDeviceProperties(gpu, props);
                    if (props.vendorID() != 0x1002) continue;
                    var dll = SymbolLookup.libraryLookup(java.nio.file.Path.of(args[0]).toAbsolutePath(), arena);
                    var linker = Linker.nativeLinker();
                    var bind = linker.downcallHandle(dll.find("rdna4_bind_render_gpu").orElseThrow(),
                            FunctionDescriptor.of(JAVA_INT, JAVA_LONG, JAVA_LONG, JAVA_INT));
                    var shutdown = linker.downcallHandle(dll.find("rdna4_shutdown").orElseThrow(), FunctionDescriptor.ofVoid());
                    var n = stack.ints(0);
                    vkGetPhysicalDeviceQueueFamilyProperties(gpu, n, null);
                    var queues = VkQueueFamilyProperties.calloc(n.get(0), stack);
                    vkGetPhysicalDeviceQueueFamilyProperties(gpu, n, queues);
                    int family = 0;
                    while ((queues.get(family).queueFlags() & VK_QUEUE_GRAPHICS_BIT) == 0) ++family;
                    if ((int)bind.invokeExact(instance.address(), gpu.address(), family) != 0) throw new AssertionError();
                    shutdown.invokeExact();
                    // Re-query after native shutdown to confirm the Java-owned instance survived.
                    boolean supported = lag.isSupported(gpu);
                    System.out.println("[P1] Java FFM adapter binding and ownership PASSED, " +
                            props.deviceNameString() + ", RenderPearl Anti-Lag support=" + supported);
                    return;
                }
                throw new AssertionError("No AMD GPU");
            } finally {
                vkDestroyInstance(instance, null);
            }
        }
    }
}

Import("env")
import os

framework_dir = env.PioPlatform().get_package_dir("framework-arduinoespressif32")
if framework_dir:
    net_inc = os.path.join(framework_dir, "libraries", "Network", "src")
    if os.path.isdir(net_inc):
        env.Append(CPPPATH=[net_inc])

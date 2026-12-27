// Qt Installer Framework - install script for DSD Nexus
// Puts the application where macOS expects it

function Component()
{
    // No-op constructor
}

Component.prototype.createOperations = function()
{
    component.createOperations();

    if (systemInfo.productType === "osx" || systemInfo.productType === "macos") {
        // Move the .app bundle to /Applications as a real app (not a symlink)
        // IFW undoes operations in reverse order during uninstall/update
        component.addOperation("Execute",
            "mv", "@TargetDir@/nexus-forge.app", "@ApplicationsDir@/Nexus Forge.app",
            "UNDOEXECUTE",
            "mv", "@ApplicationsDir@/Nexus Forge.app", "@TargetDir@/nexus-forge.app");

        // Hide the install folder (CLI tools, maintenance tool) from Finder
        component.addOperation("Execute",
            "chflags", "hidden", "@TargetDir@",
            "UNDOEXECUTE",
            "chflags", "nohidden", "@TargetDir@");
    }
}

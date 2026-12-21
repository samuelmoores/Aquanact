# Gameplay components

## Author a component

Use **Add Code File**, choose the target, and select **Create and
Exit**. Enter a **Starter Float Property** label to preview and generate a
field. Rebuild and reopen the editor to use the component. Each source
declares its registry entries with a line such as
`// AQUA_REGISTER_COMPONENT PressureDoor PressureDoor.h`. One source may
declare several components. Add the optional \`SCENE\` suffix to attach a
component to the scene manager entity when the scene is created. Each registered
class uses its factory ID as
`Name()`. Keep that ID and saved property keys stable when changing labels.

Override `Properties()` and return `EditableProperty` descriptors to let the
Entity Window edit and save settings. The default comes from the component's
member initializer. It is also possible to supply a custom getter and setter
or override `DrawEditorProperties()` in the component for advanced controls.

## Try PressureDoor

1. Open the prototype project. Add **TriggerSphere** and **PressureDoor** to a
   mesh with its origin at the intended pivot.
2. Set the trigger radius and the door angle and open time. Play and enter the
   trigger sphere. With **Required Key** blank, any entering actor opens the door.
3. Set **Required Key** to `maintenance`. Add **DoorKey** to the player entity
   and set its **Key** to `maintenance`. An actor with a different or missing
   key leaves the door closed.
4. Save and reopen the project. For the spawned variant, add the same components
   and settings to a model definition in Instance Manager and spawn it.

The prototype scene contains no preplaced PressureDoor. Attach the sample to an
entity or instance definition to try it without changing the existing level.

## Compatibility and export

Scene and instance definitions keep unresolved component properties when a
factory is missing or a schema is newer than the build supports. A component
that supports older property schemas can implement `ComponentState::Migration`.
Its migration callback upgrades the record to its current property layout.

Build Game uses the desktop executable built for the open project. Rebuild
AquanactGame after switching projects or changing component code. The
`AquanactGame.exe.project-root` sidecar on Windows identifies the project
compiled into that executable.

Configure with `AQUANACT_ENABLE_GAMEPLAY=ON` to add the optional
**GameplayHealth** component. It uses the engine damage receiver hook and
exposes Health, MaxHealth, and the Died event to bindings.

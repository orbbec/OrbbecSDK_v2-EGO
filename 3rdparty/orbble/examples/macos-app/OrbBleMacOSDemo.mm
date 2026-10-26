#import <AppKit/AppKit.h>
#import <climits>
#import <Foundation/Foundation.h>
#import <OrbBle/OrbBleObjC.h>

namespace {

constexpr int kDefaultScanTimeoutMs = 5000;
constexpr int kDefaultConnectTimeoutMs = 5000;
constexpr int kDefaultProvisionTimeoutMs = 15000;
constexpr int kRequestIpAttemptTimeoutMs = 1000;
constexpr int kRequestIpMaxAttempts = 30;
constexpr NSTimeInterval kRequestIpRetryIntervalSeconds = 1.0;

NSString* TrimmedString(NSString* text) {
    if (text == nil) {
        return @"";
    }
    return [text stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
}

BOOL StringContainsCaseInsensitive(NSString* text, NSString* token) {
    if (text.length == 0 || token.length == 0) {
        return NO;
    }
    return [text rangeOfString:token options:NSCaseInsensitiveSearch].location != NSNotFound;
}

NSString* DeviceDisplayName(ORBBLEDeviceInfo* device) {
    if (device == nil || device.deviceName.length == 0) {
        return @"<unnamed>";
    }
    return device.deviceName;
}

BOOL DeviceNameHasEgoPrefix(ORBBLEDeviceInfo* device) {
    return [[device.deviceName lowercaseString] hasPrefix:@"orb"];
}

NSString* FormatDeviceLine(ORBBLEDeviceInfo* device) {
    if (device == nil) {
        return @"<no device>";
    }

    NSString* name = device.deviceName.length > 0 ? device.deviceName : @"<unnamed>";
    NSString* address = device.deviceAddress.length > 0 ? device.deviceAddress : @"-";
    NSString* connectable = device.connectable ? @"yes" : @"no";
    return [NSString stringWithFormat:@"name=%@, address=%@, rssi=%ld, connectable=%@",
                                      name,
                                      address,
                                      static_cast<long>(device.RSSI),
                                      connectable];
}

NSString* ConnectionTargetSummary(NSString* deviceName, NSString* deviceAddress) {
    NSString* trimmedAddress = TrimmedString(deviceAddress);
    if (trimmedAddress.length > 0) {
        return [NSString stringWithFormat:@"address=%@", trimmedAddress];
    }

    NSString* trimmedName = TrimmedString(deviceName);
    if (trimmedName.length > 0) {
        return [NSString stringWithFormat:@"name=%@", trimmedName];
    }

    return @"<no target>";
}

NSString* StatusDescription(OrbBleStatus status) {
    switch (status) {
        case ORBBLE_STATUS_OK:
            return @"OK";
        case ORBBLE_STATUS_INVALID_ARGUMENT:
            return @"INVALID_ARGUMENT";
        case ORBBLE_STATUS_ADAPTER_NOT_FOUND:
            return @"ADAPTER_NOT_FOUND";
        case ORBBLE_STATUS_DEVICE_NOT_FOUND:
            return @"DEVICE_NOT_FOUND";
        case ORBBLE_STATUS_NOT_CONNECTED:
            return @"NOT_CONNECTED";
        case ORBBLE_STATUS_BUFFER_TOO_SMALL:
            return @"BUFFER_TOO_SMALL";
        case ORBBLE_STATUS_BLUETOOTH_UNAVAILABLE:
            return @"BLUETOOTH_UNAVAILABLE";
        case ORBBLE_STATUS_OPERATION_FAILED:
            return @"OPERATION_FAILED";
        case ORBBLE_STATUS_TIMEOUT:
            return @"TIMEOUT";
        case ORBBLE_STATUS_PROTOCOL_ERROR:
            return @"PROTOCOL_ERROR";
        case ORBBLE_STATUS_REMOTE_ERROR:
            return @"REMOTE_ERROR";
        case ORBBLE_STATUS_NOT_CONFIGURED:
            return @"NOT_CONFIGURED";
    }

    return [NSString stringWithFormat:@"UNKNOWN(%d)", status];
}

NSArray<ORBBLEDeviceInfo*>* SortedDevices(NSArray<ORBBLEDeviceInfo*>* devices) {
    return [devices sortedArrayUsingComparator:^NSComparisonResult(ORBBLEDeviceInfo* lhs, ORBBLEDeviceInfo* rhs) {
        const BOOL lhsNamed = lhs.deviceName.length > 0;
        const BOOL rhsNamed = rhs.deviceName.length > 0;
        if (lhsNamed != rhsNamed) {
            return lhsNamed ? NSOrderedAscending : NSOrderedDescending;
        }

        const BOOL lhsPreferred = DeviceNameHasEgoPrefix(lhs);
        const BOOL rhsPreferred = DeviceNameHasEgoPrefix(rhs);
        if (lhsPreferred != rhsPreferred) {
            return lhsPreferred ? NSOrderedAscending : NSOrderedDescending;
        }

        if (lhs.connectable != rhs.connectable) {
            return lhs.connectable ? NSOrderedAscending : NSOrderedDescending;
        }

        if (lhs.RSSI != rhs.RSSI) {
            return lhs.RSSI > rhs.RSSI ? NSOrderedAscending : NSOrderedDescending;
        }

        const NSComparisonResult nameOrder =
            [DeviceDisplayName(lhs) localizedCaseInsensitiveCompare:DeviceDisplayName(rhs)];
        if (nameOrder != NSOrderedSame) {
            return nameOrder;
        }

        return [lhs.deviceAddress localizedCaseInsensitiveCompare:rhs.deviceAddress];
    }];
}

NSArray<ORBBLECharacteristicInfo*>* SortedCharacteristics(
    NSArray<ORBBLECharacteristicInfo*>* characteristics) {
    return [characteristics sortedArrayUsingComparator:^NSComparisonResult(ORBBLECharacteristicInfo* lhs,
                                                                           ORBBLECharacteristicInfo* rhs) {
        NSComparisonResult serviceOrder = [lhs.serviceUUID localizedCaseInsensitiveCompare:rhs.serviceUUID];
        if (serviceOrder != NSOrderedSame) {
            return serviceOrder;
        }
        return [lhs.characteristicUUID localizedCaseInsensitiveCompare:rhs.characteristicUUID];
    }];
}

NSString* CapabilityText(BOOL enabled) {
    return enabled ? @"Yes" : @"-";
}

NSString* NormalizedIpAddress(NSString* text) {
    NSString* trimmed = TrimmedString(text);
    if (trimmed.length == 0) {
        return @"";
    }

    NSArray<NSString*>* segments = [trimmed componentsSeparatedByString:@"."];
    if (segments.count == 0) {
        return trimmed;
    }

    NSMutableArray<NSString*>* normalizedSegments = [[NSMutableArray alloc] initWithCapacity:segments.count];
    NSCharacterSet* nonDigits = [[NSCharacterSet decimalDigitCharacterSet] invertedSet];
    for (NSString* segment in segments) {
        if (segment.length == 0 || [segment rangeOfCharacterFromSet:nonDigits].location != NSNotFound) {
            return trimmed;
        }

        NSUInteger firstNonZeroIndex = 0;
        while (firstNonZeroIndex < segment.length && [segment characterAtIndex:firstNonZeroIndex] == '0') {
            ++firstNonZeroIndex;
        }

        if (firstNonZeroIndex >= segment.length) {
            [normalizedSegments addObject:@"0"];
        } else {
            [normalizedSegments addObject:[segment substringFromIndex:firstNonZeroIndex]];
        }
    }

    return [normalizedSegments componentsJoinedByString:@"."];
}

NSString* RequestIpStateDescription(ORBBLEIPAddressResultCode resultCode) {
    switch (resultCode) {
        case ORBBLEIPAddressResultCodeNotConfigured:
            return @"Not configured";
        case ORBBLEIPAddressResultCodeConfiguring:
            return @"Configuring";
        case ORBBLEIPAddressResultCodeConfigureFailed:
            return @"Configure failed";
        case ORBBLEIPAddressResultCodeSuccess:
            return @"Success";
    }

    return [NSString stringWithFormat:@"result=%ld", static_cast<long>(resultCode)];
}

NSTextField* MakeLabel(NSString* text, NSFont* font, NSColor* color) {
    NSTextField* label = [NSTextField labelWithString:text];
    label.font = font;
    label.textColor = color;
    label.selectable = YES;
    label.lineBreakMode = NSLineBreakByWordWrapping;
    label.cell.wraps = YES;
    label.cell.usesSingleLineMode = NO;
    label.maximumNumberOfLines = 0;
    return label;
}

NSTextField* MakeTableCell(NSString* identifier) {
    NSTextField* cell = [NSTextField labelWithString:@""];
    cell.identifier = identifier;
    cell.lineBreakMode = NSLineBreakByTruncatingTail;
    return cell;
}

NSTextField* MakeValueLabel(NSString* text) {
    return MakeLabel(text, [NSFont systemFontOfSize:12.5], NSColor.secondaryLabelColor);
}

NSStackView* MakeStack(NSUserInterfaceLayoutOrientation orientation, CGFloat spacing) {
    NSStackView* stack = [[NSStackView alloc] initWithFrame:NSZeroRect];
    stack.orientation = orientation;
    stack.alignment = orientation == NSUserInterfaceLayoutOrientationHorizontal
        ? NSLayoutAttributeCenterY
        : NSLayoutAttributeLeading;
    stack.spacing = spacing;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    return stack;
}

NSButton* MakeRoundedButton(NSString* title, id target, SEL action) {
    NSButton* button = [NSButton buttonWithTitle:title target:target action:action];
    button.bezelStyle = NSBezelStyleRounded;
    return button;
}

}  // namespace

@interface A004DeviceOption : NSObject

@property(nonatomic, copy) NSString* name;
@property(nonatomic, copy) NSString* address;
@property(nonatomic, assign) NSInteger RSSI;
@property(nonatomic, assign) BOOL connectable;
@property(nonatomic, assign) NSInteger byteCount;
@property(nonatomic, assign) BOOL selectable;
@property(nonatomic, assign) BOOL selected;

@end

@implementation A004DeviceOption
@end

@interface OrbBleMacOSDemoAppDelegate
    : NSObject<NSApplicationDelegate, NSTableViewDataSource, NSTableViewDelegate>

@property(nonatomic, strong) NSWindow* window;
@property(nonatomic, strong) ORBBLEClient* client;
@property(nonatomic, strong) dispatch_queue_t bleQueue;

@property(nonatomic, strong) NSTextField* scanTimeoutField;
@property(nonatomic, strong) NSTextField* connectTimeoutField;
@property(nonatomic, strong) NSTextField* provisionTimeoutField;
@property(nonatomic, strong) NSTextField* deviceNameField;
@property(nonatomic, strong) NSTextField* deviceAddressField;
@property(nonatomic, strong) NSComboBox* wifiSsidComboBox;
@property(nonatomic, strong) NSSecureTextField* wifiPasswordField;

@property(nonatomic, strong) NSButton* scanButton;
@property(nonatomic, strong) NSButton* connectButton;
@property(nonatomic, strong) NSButton* disconnectButton;
@property(nonatomic, strong) NSButton* refreshConnectionButton;
@property(nonatomic, strong) NSButton* listCharacteristicsButton;
@property(nonatomic, strong) NSButton* scanWiFiButton;
@property(nonatomic, strong) NSButton* configureWiFiButton;
@property(nonatomic, strong) NSButton* requestIpButton;
@property(nonatomic, strong) NSButton* syncA004Button;
@property(nonatomic, strong) NSButton* settingsButton;
@property(nonatomic, strong) NSProgressIndicator* progressIndicator;

@property(nonatomic, strong) NSTextField* summaryLabel;
@property(nonatomic, strong) NSTextField* selectedScanDeviceLabel;
@property(nonatomic, strong) NSTextField* connectionStatusLabel;
@property(nonatomic, strong) NSTextField* pairingStatusLabel;
@property(nonatomic, strong) NSTextField* characteristicsStatusLabel;
@property(nonatomic, strong) NSTextField* wifiScanStatusLabel;
@property(nonatomic, strong) NSTextField* provisioningStatusLabel;
@property(nonatomic, strong) NSTextField* ipStatusLabel;
@property(nonatomic, strong) NSTextField* a004StatusLabel;

@property(nonatomic, strong) NSTableView* deviceTableView;
@property(nonatomic, strong) NSTableView* characteristicTableView;
@property(nonatomic, strong) NSTableView* pairingTableView;
@property(nonatomic, strong) NSTextView* logTextView;

@property(nonatomic, strong) NSMutableArray<ORBBLEDeviceInfo*>* devices;
@property(nonatomic, strong) NSMutableArray<ORBBLECharacteristicInfo*>* characteristics;
@property(nonatomic, strong) NSMutableArray<A004DeviceOption*>* a004Options;

@property(nonatomic, assign) BOOL operationInProgress;
@property(nonatomic, assign) BOOL connected;
@property(nonatomic, assign) uint16_t currentMtu;

@end

@implementation OrbBleMacOSDemoAppDelegate

- (instancetype)init {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    _devices = [[NSMutableArray alloc] init];
    _characteristics = [[NSMutableArray alloc] init];
    _a004Options = [[NSMutableArray alloc] init];
    _bleQueue = dispatch_queue_create("com.orbble.macos-demo.ble", DISPATCH_QUEUE_SERIAL);

    OrbBleStatus createStatus = ORBBLE_STATUS_OPERATION_FAILED;
    _client = [[ORBBLEClient alloc] initWithStatus:&createStatus];
    _connected = NO;
    _currentMtu = 0;
    _operationInProgress = NO;
    return self;
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;

    [self installMainMenu];
    [self buildWindow];
    [self.window center];
    [self.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];

    if (self.client != nil) {
        self.summaryLabel.stringValue =
            @"Ready. Run a BLE scan, select a device, then connect to start the workflow.";
        [self appendLog:@"App launched. Scan first, then connect to list characteristics, provision Wi-Fi, request IP, and sync pairing devices."];
    } else {
        self.summaryLabel.stringValue =
            @"Failed to create the OrbBle client. Check the packaged library and launch logs.";
        [self appendLog:@"Failed to create the OrbBle client during startup."];
    }

    [self updateActionStates];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    (void)sender;
    return YES;
}

- (void)installMainMenu {
    NSMenu* mainMenu = [[NSMenu alloc] initWithTitle:@"MainMenu"];
    NSMenuItem* appMenuItem = [[NSMenuItem alloc] initWithTitle:@"" action:nil keyEquivalent:@""];
    [mainMenu addItem:appMenuItem];

    NSMenu* appMenu = [[NSMenu alloc] initWithTitle:@"Application"];
    NSString* applicationName = NSRunningApplication.currentApplication.localizedName ?: @"OrbBleMacOSDemo";
    NSString* quitTitle = [NSString stringWithFormat:@"Quit %@", applicationName];
    NSMenuItem* quitItem = [[NSMenuItem alloc] initWithTitle:quitTitle
                                                      action:@selector(terminate:)
                                               keyEquivalent:@"q"];
    [appMenu addItem:quitItem];
    appMenuItem.submenu = appMenu;
    NSApp.mainMenu = mainMenu;
}

- (void)buildWindow {
    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0.0, 0.0, 1440.0, 980.0)
                                              styleMask:(NSWindowStyleMaskTitled |
                                                         NSWindowStyleMaskClosable |
                                                         NSWindowStyleMaskMiniaturizable |
                                                         NSWindowStyleMaskResizable)
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    self.window.title = @"OrbBle macOS Demo";
    self.window.minSize = NSMakeSize(1240.0, 860.0);

    NSView* contentView = self.window.contentView;
    NSStackView* rootStack = MakeStack(NSUserInterfaceLayoutOrientationVertical, 16.0);
    rootStack.edgeInsets = NSEdgeInsetsMake(24.0, 24.0, 24.0, 24.0);
    [contentView addSubview:rootStack];

    [NSLayoutConstraint activateConstraints:@[
        [rootStack.leadingAnchor constraintEqualToAnchor:contentView.leadingAnchor],
        [rootStack.trailingAnchor constraintEqualToAnchor:contentView.trailingAnchor],
        [rootStack.topAnchor constraintEqualToAnchor:contentView.topAnchor],
        [rootStack.bottomAnchor constraintEqualToAnchor:contentView.bottomAnchor],
    ]];

    NSTextField* titleLabel = MakeLabel(@"OrbBle macOS Demo",
                                        [NSFont systemFontOfSize:26.0 weight:NSFontWeightSemibold],
                                        NSColor.labelColor);
    NSTextField* subtitleLabel = MakeLabel(
        @"Use the native app bundle to grant Bluetooth access, scan for nearby BLE devices, connect, inspect characteristics, provision Wi-Fi, request IP state, and handle pairing through macOS system prompts.",
        [NSFont systemFontOfSize:13.0],
        NSColor.secondaryLabelColor);

    [rootStack addArrangedSubview:titleLabel];
    [rootStack addArrangedSubview:subtitleLabel];

    NSStackView* controlsRow = MakeStack(NSUserInterfaceLayoutOrientationHorizontal, 12.0);

    NSTextField* scanTimeoutTitle = MakeLabel(@"Scan Timeout (ms)",
                                              [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium],
                                              NSColor.labelColor);
    scanTimeoutTitle.selectable = NO;
    self.scanTimeoutField = [[NSTextField alloc] initWithFrame:NSZeroRect];
    self.scanTimeoutField.stringValue = [NSString stringWithFormat:@"%d", kDefaultScanTimeoutMs];
    [self.scanTimeoutField.widthAnchor constraintEqualToConstant:88.0].active = YES;

    NSTextField* connectTimeoutTitle = MakeLabel(@"Connect Timeout (ms)",
                                                 [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium],
                                                 NSColor.labelColor);
    connectTimeoutTitle.selectable = NO;
    self.connectTimeoutField = [[NSTextField alloc] initWithFrame:NSZeroRect];
    self.connectTimeoutField.stringValue = [NSString stringWithFormat:@"%d", kDefaultConnectTimeoutMs];
    [self.connectTimeoutField.widthAnchor constraintEqualToConstant:88.0].active = YES;

    NSTextField* provisionTimeoutTitle = MakeLabel(@"Wi-Fi Timeout (ms)",
                                                   [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium],
                                                   NSColor.labelColor);
    provisionTimeoutTitle.selectable = NO;
    self.provisionTimeoutField = [[NSTextField alloc] initWithFrame:NSZeroRect];
    self.provisionTimeoutField.stringValue = [NSString stringWithFormat:@"%d", kDefaultProvisionTimeoutMs];
    [self.provisionTimeoutField.widthAnchor constraintEqualToConstant:88.0].active = YES;

    self.scanButton = MakeRoundedButton(@"Run BLE Scan", self, @selector(runScan:));
    self.settingsButton = MakeRoundedButton(@"Open Bluetooth Privacy Settings",
                                            self,
                                            @selector(openBluetoothPrivacySettings:));

    self.progressIndicator = [[NSProgressIndicator alloc] initWithFrame:NSZeroRect];
    self.progressIndicator.style = NSProgressIndicatorStyleSpinning;
    self.progressIndicator.displayedWhenStopped = NO;

    [controlsRow addArrangedSubview:scanTimeoutTitle];
    [controlsRow addArrangedSubview:self.scanTimeoutField];
    [controlsRow addArrangedSubview:connectTimeoutTitle];
    [controlsRow addArrangedSubview:self.connectTimeoutField];
    [controlsRow addArrangedSubview:provisionTimeoutTitle];
    [controlsRow addArrangedSubview:self.provisionTimeoutField];
    [controlsRow addArrangedSubview:self.scanButton];
    [controlsRow addArrangedSubview:self.settingsButton];
    [controlsRow addArrangedSubview:self.progressIndicator];

    [rootStack addArrangedSubview:controlsRow];

    self.summaryLabel = MakeLabel(@"Initializing OrbBle client...",
                                  [NSFont systemFontOfSize:13.0],
                                  NSColor.secondaryLabelColor);
    [rootStack addArrangedSubview:self.summaryLabel];

    NSStackView* columns = MakeStack(NSUserInterfaceLayoutOrientationHorizontal, 20.0);
    columns.alignment = NSLayoutAttributeTop;
    columns.distribution = NSStackViewDistributionFillEqually;

    NSStackView* leftColumn = MakeStack(NSUserInterfaceLayoutOrientationVertical, 16.0);
    NSStackView* rightColumn = MakeStack(NSUserInterfaceLayoutOrientationVertical, 16.0);

    [columns addArrangedSubview:leftColumn];
    [columns addArrangedSubview:rightColumn];
    [rightColumn.widthAnchor constraintEqualToAnchor:leftColumn.widthAnchor].active = YES;

    [rootStack addArrangedSubview:columns];

    [self buildScanSectionInStack:leftColumn];
    [self buildA004SectionInStack:leftColumn];
    [self buildConnectionSectionInStack:rightColumn];
    [self buildCharacteristicsSectionInStack:rightColumn];
    [self buildProvisioningSectionInStack:rightColumn];
    [self buildLogSectionInStack:rightColumn];
}

- (void)buildScanSectionInStack:(NSStackView*)stack {
    NSTextField* header = MakeLabel(@"Nearby BLE Devices",
                                    [NSFont systemFontOfSize:15.0 weight:NSFontWeightSemibold],
                                    NSColor.labelColor);
    header.selectable = NO;
    [stack addArrangedSubview:header];

    NSTextField* hint = MakeValueLabel(
        @"Scan while disconnected, then select a row to fill the connect target fields. Address is preferred when both name and address are available.");
    [stack addArrangedSubview:hint];

    NSScrollView* tableScrollView = [[NSScrollView alloc] initWithFrame:NSZeroRect];
    tableScrollView.hasVerticalScroller = YES;
    tableScrollView.borderType = NSBezelBorder;
    tableScrollView.translatesAutoresizingMaskIntoConstraints = NO;
    [tableScrollView.heightAnchor constraintEqualToConstant:320.0].active = YES;

    self.deviceTableView = [[NSTableView alloc] initWithFrame:NSZeroRect];
    self.deviceTableView.usesAlternatingRowBackgroundColors = YES;
    self.deviceTableView.headerView = [[NSTableHeaderView alloc] initWithFrame:NSZeroRect];
    self.deviceTableView.dataSource = self;
    self.deviceTableView.delegate = self;
    self.deviceTableView.rowSizeStyle = NSTableViewRowSizeStyleMedium;

    NSArray<NSDictionary*>* columns = @[
        @{@"id" : @"name", @"title" : @"Name", @"width" : @220.0},
        @{@"id" : @"address", @"title" : @"Address", @"width" : @200.0},
        @{@"id" : @"rssi", @"title" : @"RSSI", @"width" : @70.0},
        @{@"id" : @"connectable", @"title" : @"Connectable", @"width" : @100.0},
    ];

    for (NSDictionary* columnInfo in columns) {
        NSTableColumn* column = [[NSTableColumn alloc] initWithIdentifier:columnInfo[@"id"]];
        column.title = columnInfo[@"title"];
        column.width = [columnInfo[@"width"] doubleValue];
        [self.deviceTableView addTableColumn:column];
    }

    tableScrollView.documentView = self.deviceTableView;
    [stack addArrangedSubview:tableScrollView];

    self.selectedScanDeviceLabel = MakeValueLabel(
        @"No scan row selected yet. You can still type a device name or address manually.");
    [stack addArrangedSubview:self.selectedScanDeviceLabel];
}

- (void)buildA004SectionInStack:(NSStackView*)stack {
    NSTextField* header = MakeLabel(@"Device Pairing List",
                                    [NSFont systemFontOfSize:15.0 weight:NSFontWeightSemibold],
                                    NSColor.labelColor);
    header.selectable = NO;
    [stack addArrangedSubview:header];

    NSTextField* hint = MakeValueLabel(
        @"Pick up to 8 named scan results. The selected devices are sent to the connected device as its pairing list. System Bluetooth pairing prompts are still handled by macOS during connect.");
    [stack addArrangedSubview:hint];

    NSScrollView* tableScrollView = [[NSScrollView alloc] initWithFrame:NSZeroRect];
    tableScrollView.hasVerticalScroller = YES;
    tableScrollView.borderType = NSBezelBorder;
    tableScrollView.translatesAutoresizingMaskIntoConstraints = NO;
    [tableScrollView.heightAnchor constraintEqualToConstant:220.0].active = YES;

    self.pairingTableView = [[NSTableView alloc] initWithFrame:NSZeroRect];
    self.pairingTableView.usesAlternatingRowBackgroundColors = YES;
    self.pairingTableView.headerView = [[NSTableHeaderView alloc] initWithFrame:NSZeroRect];
    self.pairingTableView.dataSource = self;
    self.pairingTableView.delegate = self;
    self.pairingTableView.rowSizeStyle = NSTableViewRowSizeStyleMedium;

    NSArray<NSDictionary*>* columns = @[
        @{@"id" : @"selected", @"title" : @"Use", @"width" : @46.0},
        @{@"id" : @"name", @"title" : @"Name", @"width" : @210.0},
        @{@"id" : @"address", @"title" : @"Address", @"width" : @170.0},
        @{@"id" : @"rssi", @"title" : @"RSSI", @"width" : @60.0},
        @{@"id" : @"connectable", @"title" : @"Connectable", @"width" : @92.0},
        @{@"id" : @"state", @"title" : @"State", @"width" : @130.0},
    ];

    for (NSDictionary* columnInfo in columns) {
        NSTableColumn* column = [[NSTableColumn alloc] initWithIdentifier:columnInfo[@"id"]];
        column.title = columnInfo[@"title"];
        column.width = [columnInfo[@"width"] doubleValue];
        [self.pairingTableView addTableColumn:column];
    }

    tableScrollView.documentView = self.pairingTableView;
    [stack addArrangedSubview:tableScrollView];

    self.syncA004Button = MakeRoundedButton(@"Sync Pairing List", self, @selector(syncA004Names:));
    [stack addArrangedSubview:self.syncA004Button];

    self.a004StatusLabel = MakeValueLabel(
        @"Run a BLE scan to populate pairing devices, then connect to the target device and sync the pairing list.");
    [stack addArrangedSubview:self.a004StatusLabel];
}

- (void)buildConnectionSectionInStack:(NSStackView*)stack {
    NSTextField* header = MakeLabel(@"Connection And Pairing",
                                    [NSFont systemFontOfSize:15.0 weight:NSFontWeightSemibold],
                                    NSColor.labelColor);
    header.selectable = NO;
    [stack addArrangedSubview:header];

    NSTextField* hint = MakeValueLabel(
        @"Connect to one active BLE device first. If the accessory needs pairing, macOS will show the system prompt during this step.");
    [stack addArrangedSubview:hint];

    NSStackView* targetRow = MakeStack(NSUserInterfaceLayoutOrientationHorizontal, 10.0);

    NSTextField* deviceNameTitle = MakeLabel(@"Device Name",
                                             [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium],
                                             NSColor.labelColor);
    deviceNameTitle.selectable = NO;
    self.deviceNameField = [[NSTextField alloc] initWithFrame:NSZeroRect];
    self.deviceNameField.placeholderString = @"Orb_S234D6K1";
    [self.deviceNameField.widthAnchor constraintGreaterThanOrEqualToConstant:220.0].active = YES;

    NSTextField* deviceAddressTitle = MakeLabel(@"Device Address",
                                                [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium],
                                                NSColor.labelColor);
    deviceAddressTitle.selectable = NO;
    self.deviceAddressField = [[NSTextField alloc] initWithFrame:NSZeroRect];
    self.deviceAddressField.placeholderString = @"BE:EF:BE:EF:FC:84";
    [self.deviceAddressField.widthAnchor constraintGreaterThanOrEqualToConstant:220.0].active = YES;

    [targetRow addArrangedSubview:deviceNameTitle];
    [targetRow addArrangedSubview:self.deviceNameField];
    [targetRow addArrangedSubview:deviceAddressTitle];
    [targetRow addArrangedSubview:self.deviceAddressField];
    [stack addArrangedSubview:targetRow];

    NSStackView* buttonRow = MakeStack(NSUserInterfaceLayoutOrientationHorizontal, 10.0);
    self.connectButton = MakeRoundedButton(@"Connect", self, @selector(connectToTarget:));
    self.disconnectButton = MakeRoundedButton(@"Disconnect", self, @selector(disconnectFromTarget:));
    self.refreshConnectionButton = MakeRoundedButton(@"Refresh Connection Status",
                                                     self,
                                                     @selector(refreshConnectionStatus:));
    [buttonRow addArrangedSubview:self.connectButton];
    [buttonRow addArrangedSubview:self.disconnectButton];
    [buttonRow addArrangedSubview:self.refreshConnectionButton];
    [stack addArrangedSubview:buttonRow];

    self.connectionStatusLabel = MakeValueLabel(@"Not connected.");
    self.pairingStatusLabel = MakeValueLabel(
        @"Pairing is system-managed on macOS. Connect the device and approve the system prompt if one appears.");
    [stack addArrangedSubview:self.connectionStatusLabel];
    [stack addArrangedSubview:self.pairingStatusLabel];
}

- (void)buildCharacteristicsSectionInStack:(NSStackView*)stack {
    NSStackView* headerRow = MakeStack(NSUserInterfaceLayoutOrientationHorizontal, 10.0);

    NSTextField* header = MakeLabel(@"Characteristics",
                                    [NSFont systemFontOfSize:15.0 weight:NSFontWeightSemibold],
                                    NSColor.labelColor);
    header.selectable = NO;
    self.listCharacteristicsButton = MakeRoundedButton(@"List Characteristics",
                                                       self,
                                                       @selector(listCharacteristics:));

    [headerRow addArrangedSubview:header];
    [headerRow addArrangedSubview:self.listCharacteristicsButton];
    [stack addArrangedSubview:headerRow];

    self.characteristicsStatusLabel = MakeValueLabel(
        @"Connect first, then enumerate services and characteristics on the active device.");
    [stack addArrangedSubview:self.characteristicsStatusLabel];

    NSScrollView* tableScrollView = [[NSScrollView alloc] initWithFrame:NSZeroRect];
    tableScrollView.hasVerticalScroller = YES;
    tableScrollView.borderType = NSBezelBorder;
    tableScrollView.translatesAutoresizingMaskIntoConstraints = NO;
    [tableScrollView.heightAnchor constraintEqualToConstant:220.0].active = YES;

    self.characteristicTableView = [[NSTableView alloc] initWithFrame:NSZeroRect];
    self.characteristicTableView.usesAlternatingRowBackgroundColors = YES;
    self.characteristicTableView.headerView = [[NSTableHeaderView alloc] initWithFrame:NSZeroRect];
    self.characteristicTableView.dataSource = self;
    self.characteristicTableView.delegate = self;
    self.characteristicTableView.rowSizeStyle = NSTableViewRowSizeStyleMedium;

    NSArray<NSDictionary*>* columns = @[
        @{@"id" : @"service", @"title" : @"Service UUID", @"width" : @220.0},
        @{@"id" : @"characteristic", @"title" : @"Characteristic UUID", @"width" : @220.0},
        @{@"id" : @"read", @"title" : @"Read", @"width" : @50.0},
        @{@"id" : @"write_request", @"title" : @"Write Req", @"width" : @80.0},
        @{@"id" : @"write_command", @"title" : @"Write Cmd", @"width" : @80.0},
        @{@"id" : @"notify", @"title" : @"Notify", @"width" : @60.0},
        @{@"id" : @"indicate", @"title" : @"Indicate", @"width" : @60.0},
    ];

    for (NSDictionary* columnInfo in columns) {
        NSTableColumn* column = [[NSTableColumn alloc] initWithIdentifier:columnInfo[@"id"]];
        column.title = columnInfo[@"title"];
        column.width = [columnInfo[@"width"] doubleValue];
        [self.characteristicTableView addTableColumn:column];
    }

    tableScrollView.documentView = self.characteristicTableView;
    [stack addArrangedSubview:tableScrollView];
}

- (void)buildProvisioningSectionInStack:(NSStackView*)stack {
    NSTextField* header = MakeLabel(@"Wi-Fi Provisioning And IP",
                                    [NSFont systemFontOfSize:15.0 weight:NSFontWeightSemibold],
                                    NSColor.labelColor);
    header.selectable = NO;
    [stack addArrangedSubview:header];

    NSTextField* hint = MakeValueLabel(
        @"Scan Wi-Fi retrieves SSIDs from the connected device. Provisioning writes the Wi-Fi credentials, while IP requests poll the device until success or a terminal state.");
    [stack addArrangedSubview:hint];

    NSStackView* wifiRow = MakeStack(NSUserInterfaceLayoutOrientationHorizontal, 10.0);

    NSTextField* ssidTitle = MakeLabel(@"Wi-Fi SSID",
                                       [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium],
                                       NSColor.labelColor);
    ssidTitle.selectable = NO;
    self.wifiSsidComboBox = [[NSComboBox alloc] initWithFrame:NSZeroRect];
    self.wifiSsidComboBox.completes = YES;
    self.wifiSsidComboBox.numberOfVisibleItems = 8;
    self.wifiSsidComboBox.toolTip = @"Select a network returned by Scan Wi-Fi or enter an SSID manually.";
    [self.wifiSsidComboBox.widthAnchor constraintGreaterThanOrEqualToConstant:220.0].active = YES;

    NSTextField* passwordTitle = MakeLabel(@"Wi-Fi Password",
                                           [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium],
                                           NSColor.labelColor);
    passwordTitle.selectable = NO;
    self.wifiPasswordField = [[NSSecureTextField alloc] initWithFrame:NSZeroRect];
    [self.wifiPasswordField.widthAnchor constraintGreaterThanOrEqualToConstant:220.0].active = YES;

    [wifiRow addArrangedSubview:ssidTitle];
    [wifiRow addArrangedSubview:self.wifiSsidComboBox];
    [wifiRow addArrangedSubview:passwordTitle];
    [wifiRow addArrangedSubview:self.wifiPasswordField];
    [stack addArrangedSubview:wifiRow];

    NSStackView* buttonsRow = MakeStack(NSUserInterfaceLayoutOrientationHorizontal, 10.0);
    self.scanWiFiButton = MakeRoundedButton(@"Scan Wi-Fi", self, @selector(scanWiFi:));
    self.configureWiFiButton = MakeRoundedButton(@"Configure Wi-Fi", self, @selector(configureWiFi:));
    self.requestIpButton = MakeRoundedButton(@"Request IP", self, @selector(requestIPAddress:));
    [buttonsRow addArrangedSubview:self.scanWiFiButton];
    [buttonsRow addArrangedSubview:self.configureWiFiButton];
    [buttonsRow addArrangedSubview:self.requestIpButton];
    [stack addArrangedSubview:buttonsRow];

    self.wifiScanStatusLabel = MakeValueLabel(
        @"Connect first, then scan Wi-Fi to populate the SSID list.");
    self.provisioningStatusLabel = MakeValueLabel(
        @"Connect first, then send Wi-Fi credentials to the device.");
    self.ipStatusLabel = MakeValueLabel(
        @"After provisioning succeeds, request IP until the device returns a terminal status.");
    [stack addArrangedSubview:self.wifiScanStatusLabel];
    [stack addArrangedSubview:self.provisioningStatusLabel];
    [stack addArrangedSubview:self.ipStatusLabel];
}

- (void)buildLogSectionInStack:(NSStackView*)stack {
    NSTextField* header = MakeLabel(@"Log Output",
                                    [NSFont systemFontOfSize:15.0 weight:NSFontWeightSemibold],
                                    NSColor.labelColor);
    header.selectable = NO;
    [stack addArrangedSubview:header];

    NSScrollView* logScrollView = [[NSScrollView alloc] initWithFrame:NSZeroRect];
    logScrollView.hasVerticalScroller = YES;
    logScrollView.borderType = NSBezelBorder;
    logScrollView.translatesAutoresizingMaskIntoConstraints = NO;
    [logScrollView.heightAnchor constraintEqualToConstant:180.0].active = YES;

    self.logTextView = [[NSTextView alloc] initWithFrame:NSZeroRect];
    self.logTextView.editable = NO;
    self.logTextView.richText = NO;
    self.logTextView.automaticQuoteSubstitutionEnabled = NO;
    self.logTextView.automaticDashSubstitutionEnabled = NO;
    self.logTextView.font = [NSFont monospacedSystemFontOfSize:12.0 weight:NSFontWeightRegular];
    self.logTextView.textContainerInset = NSMakeSize(12.0, 12.0);

    logScrollView.documentView = self.logTextView;
    [stack addArrangedSubview:logScrollView];
}

- (void)updateActionStates {
    BOOL hasClient = self.client != nil;
    BOOL busy = self.operationInProgress;

    self.scanButton.enabled = hasClient && !busy && !self.connected;
    self.connectButton.enabled = hasClient && !busy && !self.connected;
    self.disconnectButton.enabled = hasClient && !busy && self.connected;
    self.refreshConnectionButton.enabled = hasClient && !busy;
    self.listCharacteristicsButton.enabled = hasClient && !busy && self.connected;
    self.scanWiFiButton.enabled = hasClient && !busy && self.connected;
    self.configureWiFiButton.enabled = hasClient && !busy && self.connected;
    self.requestIpButton.enabled = hasClient && !busy && self.connected;
    self.syncA004Button.enabled = hasClient && !busy && self.connected && self.a004Options.count > 0;
    self.settingsButton.enabled = YES;

    if (busy) {
        [self.progressIndicator startAnimation:nil];
    } else {
        [self.progressIndicator stopAnimation:nil];
    }
}

- (void)beginOperationWithSummary:(NSString*)summary {
    self.operationInProgress = YES;
    self.summaryLabel.stringValue = summary;
    [self updateActionStates];
}

- (void)endOperation {
    self.operationInProgress = NO;
    [self updateActionStates];
}

- (void)applySelectedScannedDeviceToInputs {
    NSInteger selectedRow = self.deviceTableView.selectedRow;
    if (selectedRow < 0 || selectedRow >= static_cast<NSInteger>(self.devices.count)) {
        self.selectedScanDeviceLabel.stringValue =
            @"No scan row selected yet. You can still type a device name or address manually.";
        return;
    }

    ORBBLEDeviceInfo* device = self.devices[static_cast<NSUInteger>(selectedRow)];
    self.selectedScanDeviceLabel.stringValue =
        [NSString stringWithFormat:@"Selected scan row: %@", FormatDeviceLine(device)];
    self.deviceNameField.stringValue = device.deviceName ?: @"";
    self.deviceAddressField.stringValue = device.deviceAddress ?: @"";
}

- (void)applyDevices:(NSArray<ORBBLEDeviceInfo*>*)devices {
    [self.devices removeAllObjects];
    [self.devices addObjectsFromArray:SortedDevices(devices)];
    [self.deviceTableView reloadData];

    [self rebuildA004OptionsFromDevices:self.devices];

    NSInteger preferredRow = -1;
    NSString* currentAddress = TrimmedString(self.deviceAddressField.stringValue);
    NSString* currentName = TrimmedString(self.deviceNameField.stringValue);
    for (NSUInteger index = 0; index < self.devices.count; ++index) {
        ORBBLEDeviceInfo* device = self.devices[index];
        if (currentAddress.length > 0 && [device.deviceAddress isEqualToString:currentAddress]) {
            preferredRow = static_cast<NSInteger>(index);
            break;
        }
        if (preferredRow < 0 && currentName.length > 0 && [device.deviceName isEqualToString:currentName]) {
            preferredRow = static_cast<NSInteger>(index);
        }
    }

    if (preferredRow < 0 && self.devices.count > 0) {
        for (NSUInteger index = 0; index < self.devices.count; ++index) {
            if (self.devices[index].connectable) {
                preferredRow = static_cast<NSInteger>(index);
                break;
            }
        }
    }

    if (preferredRow < 0 && self.devices.count > 0) {
        preferredRow = 0;
    }

    if (preferredRow >= 0) {
        [self.deviceTableView selectRowIndexes:[NSIndexSet indexSetWithIndex:static_cast<NSUInteger>(preferredRow)]
                          byExtendingSelection:NO];
    } else {
        [self.deviceTableView deselectAll:nil];
    }

    [self applySelectedScannedDeviceToInputs];
}

- (void)applyCharacteristics:(NSArray<ORBBLECharacteristicInfo*>*)characteristics {
    [self.characteristics removeAllObjects];
    [self.characteristics addObjectsFromArray:SortedCharacteristics(characteristics)];
    [self.characteristicTableView reloadData];
}

- (void)clearCharacteristics {
    [self.characteristics removeAllObjects];
    [self.characteristicTableView reloadData];
}

- (void)applyWifiScanResults:(NSArray<ORBBLEWifiScanResult*>*)results {
    NSString* enteredSSID = self.wifiSsidComboBox.stringValue ?: @"";
    NSMutableOrderedSet<NSString*>* uniqueSSIDs = [[NSMutableOrderedSet alloc] init];
    for (ORBBLEWifiScanResult* result in results) {
        NSString* ssid = result.SSID ?: @"";
        if (ssid.length > 0) {
            [uniqueSSIDs addObject:ssid];
        }
    }

    [self.wifiSsidComboBox removeAllItems];
    [self.wifiSsidComboBox addItemsWithObjectValues:uniqueSSIDs.array];

    NSInteger selectedIndex = [self.wifiSsidComboBox indexOfItemWithObjectValue:enteredSSID];
    if (selectedIndex != NSNotFound) {
        [self.wifiSsidComboBox selectItemAtIndex:selectedIndex];
    } else {
        self.wifiSsidComboBox.stringValue = enteredSSID;
    }
}

- (void)rebuildA004OptionsFromDevices:(NSArray<ORBBLEDeviceInfo*>*)devices {
    NSMutableDictionary<NSString*, NSNumber*>* previousSelectionByName = [[NSMutableDictionary alloc] init];
    for (A004DeviceOption* option in self.a004Options) {
        previousSelectionByName[option.name] = @(option.selected);
    }

    NSArray<ORBBLEDeviceInfo*>* sortedDevices =
        [devices sortedArrayUsingComparator:^NSComparisonResult(ORBBLEDeviceInfo* lhs, ORBBLEDeviceInfo* rhs) {
            if (lhs.connectable != rhs.connectable) {
                return lhs.connectable ? NSOrderedAscending : NSOrderedDescending;
            }
            if (lhs.RSSI != rhs.RSSI) {
                return lhs.RSSI > rhs.RSSI ? NSOrderedAscending : NSOrderedDescending;
            }
            NSComparisonResult nameOrder =
                [DeviceDisplayName(lhs) localizedCaseInsensitiveCompare:DeviceDisplayName(rhs)];
            if (nameOrder != NSOrderedSame) {
                return nameOrder;
            }
            return [lhs.deviceAddress localizedCaseInsensitiveCompare:rhs.deviceAddress];
        }];

    [self.a004Options removeAllObjects];

    NSMutableSet<NSString*>* seenNames = [[NSMutableSet alloc] init];
    NSInteger defaultSelectedCount = 0;
    for (ORBBLEDeviceInfo* device in sortedDevices) {
        NSString* name = TrimmedString(device.deviceName);
        if (name.length == 0 || [seenNames containsObject:name]) {
            continue;
        }

        [seenNames addObject:name];

        NSInteger byteCount = static_cast<NSInteger>([name lengthOfBytesUsingEncoding:NSUTF8StringEncoding]);
        BOOL selectable = byteCount <= ORBBLE_A004_DEVICE_NAME_MAX_LENGTH;
        BOOL selected = NO;
        NSNumber* previous = previousSelectionByName[name];
        if (selectable) {
            if (previous != nil) {
                selected = previous.boolValue;
            } else if (defaultSelectedCount < ORBBLE_A004_MAX_DEVICE_COUNT) {
                selected = YES;
                ++defaultSelectedCount;
            }
        }

        A004DeviceOption* option = [[A004DeviceOption alloc] init];
        option.name = name;
        option.address = device.deviceAddress ?: @"";
        option.RSSI = device.RSSI;
        option.connectable = device.connectable;
        option.byteCount = byteCount;
        option.selectable = selectable;
        option.selected = selected;
        [self.a004Options addObject:option];
    }

    [self reloadA004DeviceListUI];
}

- (NSString*)pairingOptionStateText:(A004DeviceOption*)option {
    if (!option.selectable) {
        return [NSString stringWithFormat:@"Name too long (%ld/%d)",
                                          static_cast<long>(option.byteCount),
                                          ORBBLE_A004_DEVICE_NAME_MAX_LENGTH];
    }
    return @"Ready";
}

- (void)reloadA004DeviceListUI {
    [self.pairingTableView reloadData];
    [self updateActionStates];
}

- (NSArray<NSString*>*)selectedA004DeviceNamesWithError:(NSString* __autoreleasing*)errorText {
    if (self.a004Options.count == 0) {
        if (errorText != nullptr) {
            *errorText = @"Run a BLE scan before syncing the pairing list.";
        }
        return nil;
    }

    NSMutableArray<NSString*>* names = [[NSMutableArray alloc] init];
    for (A004DeviceOption* option in self.a004Options) {
        if (option.selectable && option.selected && option.name.length > 0) {
            [names addObject:option.name];
        }
    }

    if (names.count == 0) {
        if (errorText != nullptr) {
            *errorText = [NSString stringWithFormat:@"Select 1 to %d pairing devices.",
                                                    ORBBLE_A004_MAX_DEVICE_COUNT];
        }
        return nil;
    }

    if (names.count > ORBBLE_A004_MAX_DEVICE_COUNT) {
        if (errorText != nullptr) {
            *errorText = [NSString stringWithFormat:@"At most %d pairing devices can be synced.",
                                                    ORBBLE_A004_MAX_DEVICE_COUNT];
        }
        return nil;
    }

    for (NSUInteger index = 0; index < names.count; ++index) {
        NSString* name = names[index];
        NSInteger byteCount = static_cast<NSInteger>([name lengthOfBytesUsingEncoding:NSUTF8StringEncoding]);
        if (byteCount > ORBBLE_A004_DEVICE_NAME_MAX_LENGTH) {
            if (errorText != nullptr) {
                *errorText = [NSString stringWithFormat:@"Name %lu exceeds %d UTF-8 bytes.",
                                                         static_cast<unsigned long>(index + 1),
                                                         ORBBLE_A004_DEVICE_NAME_MAX_LENGTH];
            }
            return nil;
        }
    }

    return [names copy];
}

- (BOOL)resolveConnectionTargetName:(NSString* __autoreleasing*)deviceName
                            address:(NSString* __autoreleasing*)deviceAddress
                        description:(NSString* __autoreleasing*)description {
    NSString* trimmedName = TrimmedString(self.deviceNameField.stringValue);
    NSString* trimmedAddress = TrimmedString(self.deviceAddressField.stringValue);
    if (trimmedName.length == 0 && trimmedAddress.length == 0) {
        return NO;
    }

    if (deviceName != nullptr) {
        *deviceName = trimmedName;
    }
    if (deviceAddress != nullptr) {
        *deviceAddress = trimmedAddress;
    }
    if (description != nullptr) {
        *description = ConnectionTargetSummary(trimmedName, trimmedAddress);
    }
    return YES;
}

- (void)runScan:(id)sender {
    (void)sender;

    if (self.operationInProgress || self.connected) {
        return;
    }

    if (self.client == nil) {
        self.summaryLabel.stringValue = @"The OrbBle client is unavailable.";
        return;
    }

    int timeoutMs = [self effectiveTimeoutFromField:self.scanTimeoutField defaultValue:kDefaultScanTimeoutMs];
    [self beginOperationWithSummary:[NSString stringWithFormat:@"Scanning for %.1f seconds...", timeoutMs / 1000.0]];
    self.selectedScanDeviceLabel.stringValue = @"Scanning...";
    self.a004StatusLabel.stringValue = @"Refreshing scan results for the pairing device list...";
    [self clearCharacteristics];
    [self appendLog:[NSString stringWithFormat:@"Starting BLE scan. timeout_ms=%d", timeoutMs]];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            NSArray<ORBBLEDeviceInfo*>* scannedDevices = nil;
            OrbBleStatus scanStatus = [strongSelf.client scanDevicesWithTimeoutMs:timeoutMs devices:&scannedDevices];
            NSString* lastError = strongSelf.client.lastErrorMessage ?: @"";

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                if (scanStatus == ORBBLE_STATUS_OK) {
                    [strongSelf applyDevices:scannedDevices ?: @[]];

                    NSUInteger namedCount = 0;
                    NSUInteger connectableCount = 0;
                    for (ORBBLEDeviceInfo* device in strongSelf.devices) {
                        if (device.deviceName.length > 0) {
                            ++namedCount;
                        }
                        if (device.connectable) {
                            ++connectableCount;
                        }
                    }

                    strongSelf.summaryLabel.stringValue =
                        [NSString stringWithFormat:@"Scan completed. Found %lu devices, %lu named, %lu connectable.",
                                                   static_cast<unsigned long>(strongSelf.devices.count),
                                                   static_cast<unsigned long>(namedCount),
                                                   static_cast<unsigned long>(connectableCount)];
                    strongSelf.a004StatusLabel.stringValue = strongSelf.a004Options.count == 0
                        ? @"Scan completed, but no named BLE devices are available for pairing list sync."
                        : [NSString stringWithFormat:@"Select 1 to %d devices, connect, then sync the pairing list.",
                                                    ORBBLE_A004_MAX_DEVICE_COUNT];
                    [strongSelf appendLog:strongSelf.summaryLabel.stringValue];
                } else {
                    [strongSelf.devices removeAllObjects];
                    [strongSelf.deviceTableView reloadData];
                    [strongSelf rebuildA004OptionsFromDevices:@[]];

                    NSString* message = lastError.length > 0
                        ? lastError
                        : [NSString stringWithFormat:@"Scan failed with status %@.", StatusDescription(scanStatus)];
                    strongSelf.summaryLabel.stringValue = message;
                    strongSelf.selectedScanDeviceLabel.stringValue =
                        @"Scan failed. Review the log and Bluetooth permission settings.";
                    strongSelf.a004StatusLabel.stringValue = @"Pairing device list was cleared because scan failed.";
                    [strongSelf appendLog:[NSString stringWithFormat:@"Scan failed. status=%@ error=%@",
                                                                      StatusDescription(scanStatus),
                                                                      message]];
                }
            });
        }
    });
}

- (void)connectToTarget:(id)sender {
    (void)sender;

    if (self.operationInProgress || self.connected || self.client == nil) {
        return;
    }

    NSString* deviceName = nil;
    NSString* deviceAddress = nil;
    NSString* targetDescription = nil;
    if (![self resolveConnectionTargetName:&deviceName address:&deviceAddress description:&targetDescription]) {
        self.connectionStatusLabel.stringValue =
            @"Enter a device address or device name, or select a scan result before connecting.";
        return;
    }

    int timeoutMs = [self effectiveTimeoutFromField:self.connectTimeoutField defaultValue:kDefaultConnectTimeoutMs];
    self.pairingStatusLabel.stringValue =
        @"Connecting now. If the device needs pairing, approve the macOS system prompt.";
    [self beginOperationWithSummary:[NSString stringWithFormat:@"Connecting to %@...", targetDescription]];
    [self appendLog:[NSString stringWithFormat:@"Connecting to %@. timeout_ms=%d", targetDescription, timeoutMs]];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            OrbBleStatus connectStatus = deviceAddress.length > 0
                ? [strongSelf.client connectByAddress:deviceAddress scanTimeoutMs:timeoutMs]
                : [strongSelf.client connectByName:deviceName scanTimeoutMs:timeoutMs];
            NSString* connectError = strongSelf.client.lastErrorMessage ?: @"";

            BOOL isConnected = NO;
            OrbBleStatus isConnectedStatus = ORBBLE_STATUS_OPERATION_FAILED;
            uint16_t mtu = 0;
            OrbBleStatus mtuStatus = ORBBLE_STATUS_OPERATION_FAILED;
            NSArray<ORBBLECharacteristicInfo*>* characteristics = @[];
            OrbBleStatus characteristicsStatus = ORBBLE_STATUS_OPERATION_FAILED;
            NSString* characteristicsError = @"";

            if (connectStatus == ORBBLE_STATUS_OK) {
                isConnectedStatus = [strongSelf.client isConnected:&isConnected];
                mtuStatus = [strongSelf.client getMTU:&mtu];
                characteristicsStatus = [strongSelf.client listCharacteristics:&characteristics];
                characteristicsError = strongSelf.client.lastErrorMessage ?: @"";
                if (isConnectedStatus != ORBBLE_STATUS_OK) {
                    isConnected = YES;
                }
            }

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                if (connectStatus == ORBBLE_STATUS_OK) {
                    strongSelf.connected = isConnected;
                    strongSelf.currentMtu = mtuStatus == ORBBLE_STATUS_OK ? mtu : 0;
                    strongSelf.connectionStatusLabel.stringValue =
                        strongSelf.currentMtu > 0
                            ? [NSString stringWithFormat:@"Connected to %@. negotiated_mtu=%u",
                                                       targetDescription,
                                                       strongSelf.currentMtu]
                            : [NSString stringWithFormat:@"Connected to %@.", targetDescription];
                    strongSelf.summaryLabel.stringValue = strongSelf.connectionStatusLabel.stringValue;
                    strongSelf.pairingStatusLabel.stringValue =
                        @"Connected. If the accessory required pairing, macOS completed or reused the system pairing during this connection.";
                    [strongSelf applyWifiScanResults:@[]];
                    strongSelf.wifiScanStatusLabel.stringValue =
                        @"Connected. Scan Wi-Fi to populate the SSID list for this device.";
                    [strongSelf appendLog:strongSelf.connectionStatusLabel.stringValue];

                    if (characteristicsStatus == ORBBLE_STATUS_OK) {
                        [strongSelf applyCharacteristics:characteristics ?: @[]];
                        strongSelf.characteristicsStatusLabel.stringValue =
                            [NSString stringWithFormat:@"Loaded %lu characteristics after connect.",
                                                       static_cast<unsigned long>(strongSelf.characteristics.count)];
                        [strongSelf appendLog:strongSelf.characteristicsStatusLabel.stringValue];
                    } else {
                        [strongSelf clearCharacteristics];
                        NSString* message = characteristicsError.length > 0
                            ? characteristicsError
                            : [NSString stringWithFormat:@"Failed to list characteristics after connect. status=%@",
                                                       StatusDescription(characteristicsStatus)];
                        strongSelf.characteristicsStatusLabel.stringValue = message;
                        [strongSelf appendLog:message];
                    }

                    if (isConnectedStatus != ORBBLE_STATUS_OK) {
                        [strongSelf appendLog:[NSString stringWithFormat:@"Connection verification returned %@.",
                                                                         StatusDescription(isConnectedStatus)]];
                    }
                } else {
                    strongSelf.connected = NO;
                    strongSelf.currentMtu = 0;
                    [strongSelf clearCharacteristics];

                    NSString* message = connectError.length > 0
                        ? connectError
                        : [NSString stringWithFormat:@"Connect failed with status %@.",
                                                    StatusDescription(connectStatus)];
                    strongSelf.connectionStatusLabel.stringValue = message;
                    strongSelf.summaryLabel.stringValue = message;
                    strongSelf.pairingStatusLabel.stringValue =
                        (StringContainsCaseInsensitive(message, @"pair") ||
                         StringContainsCaseInsensitive(message, @"auth") ||
                         StringContainsCaseInsensitive(message, @"bond"))
                            ? @"Connection may require system pairing. Retry connect and approve the macOS prompt, or open Bluetooth settings."
                            : @"Connection failed. If a system Bluetooth or pairing prompt appears, approve it and try again.";
                    [strongSelf appendLog:[NSString stringWithFormat:@"Connect failed. status=%@ error=%@",
                                                                      StatusDescription(connectStatus),
                                                                      message]];
                }

                [strongSelf updateActionStates];
            });
        }
    });
}

- (void)disconnectFromTarget:(id)sender {
    (void)sender;

    if (self.operationInProgress || !self.connected || self.client == nil) {
        return;
    }

    NSString* targetDescription = ConnectionTargetSummary(self.deviceNameField.stringValue,
                                                          self.deviceAddressField.stringValue);
    [self beginOperationWithSummary:[NSString stringWithFormat:@"Disconnecting from %@...", targetDescription]];
    [self appendLog:[NSString stringWithFormat:@"Disconnecting from %@.", targetDescription]];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            OrbBleStatus status = [strongSelf.client disconnect];
            NSString* lastError = strongSelf.client.lastErrorMessage ?: @"";

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                strongSelf.connected = NO;
                strongSelf.currentMtu = 0;
                [strongSelf clearCharacteristics];
                [strongSelf applyWifiScanResults:@[]];
                strongSelf.wifiScanStatusLabel.stringValue =
                    @"Connect first, then scan Wi-Fi to populate the SSID list.";

                if (status == ORBBLE_STATUS_OK) {
                    strongSelf.summaryLabel.stringValue = @"Disconnected.";
                    strongSelf.connectionStatusLabel.stringValue = @"Disconnected.";
                    strongSelf.characteristicsStatusLabel.stringValue =
                        @"Connect first, then enumerate services and characteristics on the active device.";
                    strongSelf.pairingStatusLabel.stringValue =
                        @"Pairing remains managed by macOS. Reconnect if you need the system prompt again.";
                    [strongSelf appendLog:@"Disconnect succeeded."];
                } else {
                    NSString* message = lastError.length > 0
                        ? lastError
                        : [NSString stringWithFormat:@"Disconnect failed with status %@.",
                                                    StatusDescription(status)];
                    strongSelf.summaryLabel.stringValue = message;
                    strongSelf.connectionStatusLabel.stringValue = message;
                    [strongSelf appendLog:[NSString stringWithFormat:@"Disconnect failed. status=%@ error=%@",
                                                                      StatusDescription(status),
                                                                      message]];
                }

                [strongSelf updateActionStates];
            });
        }
    });
}

- (void)refreshConnectionStatus:(id)sender {
    (void)sender;

    if (self.operationInProgress || self.client == nil) {
        return;
    }

    NSString* targetDescription = ConnectionTargetSummary(self.deviceNameField.stringValue,
                                                          self.deviceAddressField.stringValue);
    [self beginOperationWithSummary:[NSString stringWithFormat:@"Refreshing connection state for %@...",
                                                               targetDescription]];
    [self appendLog:@"Refreshing connection status."];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            BOOL isConnected = NO;
            OrbBleStatus connectedStatus = [strongSelf.client isConnected:&isConnected];
            NSString* lastError = strongSelf.client.lastErrorMessage ?: @"";
            uint16_t mtu = 0;
            OrbBleStatus mtuStatus = ORBBLE_STATUS_NOT_CONNECTED;
            if (connectedStatus == ORBBLE_STATUS_OK && isConnected) {
                mtuStatus = [strongSelf.client getMTU:&mtu];
            }

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                if (connectedStatus == ORBBLE_STATUS_OK) {
                    strongSelf.connected = isConnected;
                    strongSelf.currentMtu = (isConnected && mtuStatus == ORBBLE_STATUS_OK) ? mtu : 0;
                    strongSelf.connectionStatusLabel.stringValue = isConnected
                        ? (strongSelf.currentMtu > 0
                               ? [NSString stringWithFormat:@"Connected. negotiated_mtu=%u", strongSelf.currentMtu]
                               : @"Connected.")
                        : @"Not connected.";
                    strongSelf.summaryLabel.stringValue = strongSelf.connectionStatusLabel.stringValue;
                    if (!isConnected) {
                        [strongSelf clearCharacteristics];
                        strongSelf.characteristicsStatusLabel.stringValue =
                            @"Connect first, then enumerate services and characteristics on the active device.";
                    }
                    [strongSelf appendLog:strongSelf.connectionStatusLabel.stringValue];
                } else {
                    NSString* message = lastError.length > 0
                        ? lastError
                        : [NSString stringWithFormat:@"Connection status refresh failed with %@.",
                                                    StatusDescription(connectedStatus)];
                    strongSelf.summaryLabel.stringValue = message;
                    strongSelf.connectionStatusLabel.stringValue = message;
                    [strongSelf appendLog:[NSString stringWithFormat:@"Refresh failed. status=%@ error=%@",
                                                                      StatusDescription(connectedStatus),
                                                                      message]];
                }

                [strongSelf updateActionStates];
            });
        }
    });
}

- (void)listCharacteristics:(id)sender {
    (void)sender;

    if (self.operationInProgress || !self.connected || self.client == nil) {
        return;
    }

    [self beginOperationWithSummary:@"Listing characteristics..."];
    [self appendLog:@"Listing characteristics on the connected device."];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            NSArray<ORBBLECharacteristicInfo*>* characteristics = nil;
            OrbBleStatus status = [strongSelf.client listCharacteristics:&characteristics];
            NSString* lastError = strongSelf.client.lastErrorMessage ?: @"";

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                if (status == ORBBLE_STATUS_OK) {
                    [strongSelf applyCharacteristics:characteristics ?: @[]];
                    strongSelf.characteristicsStatusLabel.stringValue =
                        [NSString stringWithFormat:@"Loaded %lu characteristics.",
                                                   static_cast<unsigned long>(strongSelf.characteristics.count)];
                    strongSelf.summaryLabel.stringValue = strongSelf.characteristicsStatusLabel.stringValue;
                    [strongSelf appendLog:strongSelf.characteristicsStatusLabel.stringValue];
                } else {
                    [strongSelf clearCharacteristics];
                    NSString* message = lastError.length > 0
                        ? lastError
                        : [NSString stringWithFormat:@"List characteristics failed with %@.",
                                                    StatusDescription(status)];
                    strongSelf.characteristicsStatusLabel.stringValue = message;
                    strongSelf.summaryLabel.stringValue = message;
                    [strongSelf appendLog:[NSString stringWithFormat:@"List characteristics failed. status=%@ error=%@",
                                                                      StatusDescription(status),
                                                                      message]];
                }
            });
        }
    });
}

- (void)scanWiFi:(id)sender {
    (void)sender;

    if (self.operationInProgress || !self.connected || self.client == nil) {
        return;
    }

    int timeoutMs = [self effectiveTimeoutFromField:self.provisionTimeoutField defaultValue:kDefaultProvisionTimeoutMs];
    self.wifiScanStatusLabel.stringValue = @"Scanning Wi-Fi networks through the connected device...";
    [self beginOperationWithSummary:@"Scanning Wi-Fi networks through the connected device..."];
    [self appendLog:[NSString stringWithFormat:@"Starting Wi-Fi scan. scan_time_seconds=%d fragment_size=%d timeout_ms=%d",
                                               ORBBLE_A003_DEFAULT_SCAN_TIME_SECONDS,
                                               ORBBLE_A003_FRAGMENT_SIZE,
                                               timeoutMs]];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            NSArray<ORBBLEWifiScanResult*>* results = nil;
            uint8_t deviceStatusCode = 0;
            OrbBleStatus status = [strongSelf.client scanWiFiWithSSIDPrefix:nil
                                                               scanTimeSeconds:ORBBLE_A003_DEFAULT_SCAN_TIME_SECONDS
                                                                  fragmentSize:ORBBLE_A003_FRAGMENT_SIZE
                                                                     timeoutMs:timeoutMs
                                                              deviceStatusCode:&deviceStatusCode
                                                                       results:&results];
            NSString* lastError = strongSelf.client.lastErrorMessage ?: @"";

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                if (status == ORBBLE_STATUS_OK) {
                    [strongSelf applyWifiScanResults:results ?: @[]];
                    NSUInteger resultCount = strongSelf.wifiSsidComboBox.numberOfItems;
                    strongSelf.wifiScanStatusLabel.stringValue = resultCount > 0
                        ? [NSString stringWithFormat:@"Wi-Fi scan completed. Found %lu network%@; select one from the SSID list.",
                                                   static_cast<unsigned long>(resultCount),
                                                   resultCount == 1 ? @"" : @"s"]
                        : @"Wi-Fi scan completed. The device returned no networks.";
                    strongSelf.summaryLabel.stringValue = strongSelf.wifiScanStatusLabel.stringValue;
                    [strongSelf appendLog:strongSelf.wifiScanStatusLabel.stringValue];
                } else {
                    NSString* message = lastError.length > 0
                        ? lastError
                        : [NSString stringWithFormat:@"Wi-Fi scan failed with status %@.", StatusDescription(status)];
                    if (status == ORBBLE_STATUS_REMOTE_ERROR) {
                        message = [NSString stringWithFormat:@"Device rejected the Wi-Fi scan (status code %u): %@",
                                                           static_cast<unsigned int>(deviceStatusCode),
                                                           message];
                    }
                    strongSelf.wifiScanStatusLabel.stringValue = message;
                    strongSelf.summaryLabel.stringValue = message;
                    [strongSelf appendLog:[NSString stringWithFormat:@"Wi-Fi scan failed. status=%@ error=%@",
                                                                      StatusDescription(status),
                                                                      message]];
                }
            });
        }
    });
}

- (void)configureWiFi:(id)sender {
    (void)sender;

    if (self.operationInProgress || !self.connected || self.client == nil) {
        return;
    }

    NSString* ssid = TrimmedString(self.wifiSsidComboBox.stringValue);
    if (ssid.length == 0) {
        self.provisioningStatusLabel.stringValue = @"Wi-Fi SSID is required.";
        return;
    }

    NSString* password = self.wifiPasswordField.stringValue ?: @"";
    int timeoutMs = [self effectiveTimeoutFromField:self.provisionTimeoutField defaultValue:kDefaultProvisionTimeoutMs];

    self.provisioningStatusLabel.stringValue = @"Sending Wi-Fi credentials to the device...";
    [self beginOperationWithSummary:[NSString stringWithFormat:@"Provisioning Wi-Fi SSID %@...", ssid]];
    [self appendLog:[NSString stringWithFormat:@"Starting Wi-Fi provisioning. ssid=%@ timeout_ms=%d",
                                               ssid,
                                               timeoutMs]];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            ORBBLEWifiProvisioningResult* result = nil;
            OrbBleStatus status = [strongSelf.client configureWiFiWithSSID:ssid
                                                                     password:password
                                                                    timeoutMs:timeoutMs
                                                           provisioningResult:&result];
            NSString* lastError = strongSelf.client.lastErrorMessage ?: @"";

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                if (status == ORBBLE_STATUS_OK && result.successful) {
                    NSString* reason = TrimmedString(result.reason);
                    strongSelf.provisioningStatusLabel.stringValue = reason.length > 0
                        ? [NSString stringWithFormat:@"Wi-Fi provisioning succeeded: %@", reason]
                        : @"Wi-Fi provisioning succeeded.";
                    strongSelf.summaryLabel.stringValue = strongSelf.provisioningStatusLabel.stringValue;
                    [strongSelf appendLog:strongSelf.provisioningStatusLabel.stringValue];
                } else if (status == ORBBLE_STATUS_OK) {
                    NSString* reason = TrimmedString(result.reason);
                    strongSelf.provisioningStatusLabel.stringValue = reason.length > 0
                        ? [NSString stringWithFormat:@"Wi-Fi provisioning failed: %@", reason]
                        : @"Wi-Fi provisioning failed.";
                    strongSelf.summaryLabel.stringValue = strongSelf.provisioningStatusLabel.stringValue;
                    [strongSelf appendLog:strongSelf.provisioningStatusLabel.stringValue];
                } else {
                    NSString* message = lastError.length > 0
                        ? lastError
                        : [NSString stringWithFormat:@"Wi-Fi provisioning transport failed with %@.",
                                                    StatusDescription(status)];
                    strongSelf.provisioningStatusLabel.stringValue = message;
                    strongSelf.summaryLabel.stringValue = message;
                    [strongSelf appendLog:[NSString stringWithFormat:@"Wi-Fi provisioning failed. status=%@ error=%@",
                                                                      StatusDescription(status),
                                                                      message]];
                }
            });
        }
    });
}

- (void)requestIPAddress:(id)sender {
    (void)sender;

    if (self.operationInProgress || !self.connected || self.client == nil) {
        return;
    }

    self.ipStatusLabel.stringValue = @"Requesting IP from the device...";
    [self beginOperationWithSummary:@"Requesting IP status from the device..."];
    [self appendLog:@"Starting IP request workflow."];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            NSString* finalMessage = @"IP request finished without a terminal result.";
            NSString* finalLogMessage = finalMessage;

            for (int attempt = 1; attempt <= kRequestIpMaxAttempts; ++attempt) {
                ORBBLEIPAddressResult* result = nil;
                OrbBleStatus status =
                    [strongSelf.client requestIPAddressWithTimeoutMs:kRequestIpAttemptTimeoutMs result:&result];
                NSString* lastError = strongSelf.client.lastErrorMessage ?: @"";

                if (status != ORBBLE_STATUS_OK) {
                    finalMessage = lastError.length > 0
                        ? lastError
                        : [NSString stringWithFormat:@"IP request failed with %@.", StatusDescription(status)];
                    finalLogMessage = [NSString stringWithFormat:@"IP request failed. status=%@ error=%@",
                                                                 StatusDescription(status),
                                                                 finalMessage];
                    break;
                }

                if (result.resultCode == ORBBLEIPAddressResultCodeSuccess) {
                    NSString* ipAddress = NormalizedIpAddress(result.ipAddress);
                    finalMessage = ipAddress.length > 0
                        ? [NSString stringWithFormat:@"Device IP: %@", ipAddress]
                        : @"Device returned success without an IP address.";
                    finalLogMessage = [NSString stringWithFormat:@"IP request succeeded: %@", finalMessage];
                    break;
                }

                if (result.resultCode == ORBBLEIPAddressResultCodeConfiguring) {
                    NSString* reason = TrimmedString(result.reason);
                    NSString* progressMessage = reason.length > 0
                        ? [NSString stringWithFormat:@"IP query result: configuring (%@), retrying (%d/%d).",
                                                    reason,
                                                    attempt,
                                                    kRequestIpMaxAttempts]
                        : [NSString stringWithFormat:@"IP query result: configuring, retrying (%d/%d).",
                                                    attempt,
                                                    kRequestIpMaxAttempts];
                    dispatch_async(dispatch_get_main_queue(), ^{
                        strongSelf.ipStatusLabel.stringValue = progressMessage;
                        [strongSelf appendLog:progressMessage];
                    });

                    if (attempt == kRequestIpMaxAttempts) {
                        finalMessage = @"IP query timed out while the device was still configuring Wi-Fi.";
                        finalLogMessage = finalMessage;
                        break;
                    }

                    [NSThread sleepForTimeInterval:kRequestIpRetryIntervalSeconds];
                    continue;
                }

                NSString* reason = TrimmedString(result.reason);
                NSString* state = RequestIpStateDescription(result.resultCode);
                finalMessage = reason.length > 0
                    ? [NSString stringWithFormat:@"IP request failed: %@ (%@).", state, reason]
                    : [NSString stringWithFormat:@"IP request failed: %@.", state];
                finalLogMessage = finalMessage;
                break;
            }

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                strongSelf.ipStatusLabel.stringValue = finalMessage;
                strongSelf.summaryLabel.stringValue = finalMessage;
                [strongSelf appendLog:finalLogMessage];
            });
        }
    });
}

- (void)syncA004Names:(id)sender {
    (void)sender;

    if (self.operationInProgress || !self.connected || self.client == nil) {
        return;
    }

    NSString* validationError = nil;
    NSArray<NSString*>* selectedNames = [self selectedA004DeviceNamesWithError:&validationError];
    if (selectedNames == nil) {
        self.a004StatusLabel.stringValue = validationError ?: @"Invalid pairing device selection.";
        return;
    }

    self.a004StatusLabel.stringValue =
        [NSString stringWithFormat:@"Syncing %lu pairing devices to the connected device...",
                                   static_cast<unsigned long>(selectedNames.count)];
    [self beginOperationWithSummary:@"Syncing pairing device list..."];
    [self appendLog:[NSString stringWithFormat:@"Starting pairing device sync with %lu name(s).",
                                               static_cast<unsigned long>(selectedNames.count)]];

    OrbBleMacOSDemoAppDelegate* strongSelf = self;
    dispatch_async(self.bleQueue, ^{
        @autoreleasepool {
            uint16_t mtu = 0;
            OrbBleStatus mtuStatus = [strongSelf.client getMTU:&mtu];
            OrbBleStatus status = [strongSelf.client syncWristBluetoothNames:selectedNames];
            NSString* lastError = strongSelf.client.lastErrorMessage ?: @"";

            dispatch_async(dispatch_get_main_queue(), ^{
                [strongSelf endOperation];
                if (mtuStatus == ORBBLE_STATUS_OK) {
                    strongSelf.currentMtu = mtu;
                }

                if (status == ORBBLE_STATUS_OK) {
                    NSString* mtuSuffix = strongSelf.currentMtu > 0
                        ? [NSString stringWithFormat:@" negotiated_mtu=%u", strongSelf.currentMtu]
                        : @"";
                    strongSelf.a004StatusLabel.stringValue =
                        [NSString stringWithFormat:@"Pairing device sync succeeded with %lu devices.%@",
                                                   static_cast<unsigned long>(selectedNames.count),
                                                   mtuSuffix];
                    strongSelf.summaryLabel.stringValue = strongSelf.a004StatusLabel.stringValue;
                    [strongSelf appendLog:[NSString stringWithFormat:@"Pairing device sync succeeded. names=%@%@",
                                                                      [selectedNames componentsJoinedByString:@", "],
                                                                      mtuSuffix]];
                } else {
                    NSString* message = lastError.length > 0
                        ? lastError
                        : [NSString stringWithFormat:@"Pairing device sync failed with %@.",
                                                    StatusDescription(status)];
                    strongSelf.a004StatusLabel.stringValue = message;
                    strongSelf.summaryLabel.stringValue = message;
                    [strongSelf appendLog:[NSString stringWithFormat:@"Pairing device sync failed. status=%@ error=%@",
                                                                      StatusDescription(status),
                                                                      message]];
                }
            });
        }
    });
}

- (void)toggleA004Option:(id)sender {
    NSButton* checkbox = (NSButton*)sender;
    NSInteger index = checkbox.tag;
    if (index < 0 || index >= static_cast<NSInteger>(self.a004Options.count)) {
        return;
    }
    A004DeviceOption* option = self.a004Options[static_cast<NSUInteger>(index)];
    option.selected = checkbox.state == NSControlStateValueOn;
}

- (void)openBluetoothPrivacySettings:(id)sender {
    (void)sender;

    NSURL* settingsURL =
        [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Bluetooth"];
    if (settingsURL != nil) {
        [[NSWorkspace sharedWorkspace] openURL:settingsURL];
        [self appendLog:@"Opened System Settings > Privacy & Security > Bluetooth."];
    }
}

- (int)effectiveTimeoutFromField:(NSTextField*)field defaultValue:(int)defaultValue {
    NSInteger rawValue = field.integerValue;
    if (rawValue <= 0 || rawValue > INT_MAX) {
        field.stringValue = [NSString stringWithFormat:@"%d", defaultValue];
        return defaultValue;
    }
    return static_cast<int>(rawValue);
}

- (void)appendLog:(NSString*)message {
    if (message.length == 0) {
        return;
    }

    if (![NSThread isMainThread]) {
        dispatch_async(dispatch_get_main_queue(), ^{
            [self appendLog:message];
        });
        return;
    }

    static NSDateFormatter* formatter = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        formatter = [[NSDateFormatter alloc] init];
        formatter.dateFormat = @"yyyy-MM-dd HH:mm:ss";
    });

    NSString* timestamp = [formatter stringFromDate:[NSDate date]];
    NSString* line = [NSString stringWithFormat:@"[%@] %@\n", timestamp, message];
    NSAttributedString* attributedLine = [[NSAttributedString alloc] initWithString:line];
    [self.logTextView.textStorage appendAttributedString:attributedLine];
    [self.logTextView scrollRangeToVisible:NSMakeRange(self.logTextView.string.length, 0)];
}

- (NSInteger)numberOfRowsInTableView:(NSTableView*)tableView {
    if (tableView == self.deviceTableView) {
        return static_cast<NSInteger>(self.devices.count);
    }
    if (tableView == self.characteristicTableView) {
        return static_cast<NSInteger>(self.characteristics.count);
    }
    if (tableView == self.pairingTableView) {
        return static_cast<NSInteger>(self.a004Options.count);
    }
    return 0;
}

- (NSView*)tableView:(NSTableView*)tableView
   viewForTableColumn:(NSTableColumn*)tableColumn
                  row:(NSInteger)row {
    if (tableView == self.deviceTableView) {
        if (row < 0 || row >= static_cast<NSInteger>(self.devices.count)) {
            return nil;
        }

        ORBBLEDeviceInfo* device = self.devices[static_cast<NSUInteger>(row)];
        NSTextField* cell = [tableView makeViewWithIdentifier:tableColumn.identifier owner:self];
        if (cell == nil) {
            cell = MakeTableCell(tableColumn.identifier);
        }

        if ([tableColumn.identifier isEqualToString:@"name"]) {
            cell.stringValue = DeviceDisplayName(device);
            cell.textColor = DeviceNameHasEgoPrefix(device) ? NSColor.controlAccentColor : NSColor.labelColor;
        } else if ([tableColumn.identifier isEqualToString:@"address"]) {
            cell.stringValue = device.deviceAddress.length > 0 ? device.deviceAddress : @"-";
            cell.textColor = NSColor.labelColor;
        } else if ([tableColumn.identifier isEqualToString:@"rssi"]) {
            cell.stringValue = [NSString stringWithFormat:@"%ld", static_cast<long>(device.RSSI)];
            cell.textColor = NSColor.labelColor;
        } else if ([tableColumn.identifier isEqualToString:@"connectable"]) {
            cell.stringValue = device.connectable ? @"Yes" : @"No";
            cell.textColor = device.connectable ? NSColor.labelColor : NSColor.secondaryLabelColor;
        } else {
            cell.stringValue = @"";
            cell.textColor = NSColor.labelColor;
        }

        return cell;
    }

    if (tableView == self.characteristicTableView) {
        if (row < 0 || row >= static_cast<NSInteger>(self.characteristics.count)) {
            return nil;
        }

        ORBBLECharacteristicInfo* characteristic = self.characteristics[static_cast<NSUInteger>(row)];
        NSTextField* cell = [tableView makeViewWithIdentifier:tableColumn.identifier owner:self];
        if (cell == nil) {
            cell = MakeTableCell(tableColumn.identifier);
        }

        if ([tableColumn.identifier isEqualToString:@"service"]) {
            cell.stringValue = characteristic.serviceUUID ?: @"";
        } else if ([tableColumn.identifier isEqualToString:@"characteristic"]) {
            cell.stringValue = characteristic.characteristicUUID ?: @"";
        } else if ([tableColumn.identifier isEqualToString:@"read"]) {
            cell.stringValue = CapabilityText(characteristic.canRead);
        } else if ([tableColumn.identifier isEqualToString:@"write_request"]) {
            cell.stringValue = CapabilityText(characteristic.canWriteRequest);
        } else if ([tableColumn.identifier isEqualToString:@"write_command"]) {
            cell.stringValue = CapabilityText(characteristic.canWriteCommand);
        } else if ([tableColumn.identifier isEqualToString:@"notify"]) {
            cell.stringValue = CapabilityText(characteristic.canNotify);
        } else if ([tableColumn.identifier isEqualToString:@"indicate"]) {
            cell.stringValue = CapabilityText(characteristic.canIndicate);
        } else {
            cell.stringValue = @"";
        }

        cell.textColor = NSColor.labelColor;
        return cell;
    }

    if (tableView == self.pairingTableView) {
        if (row < 0 || row >= static_cast<NSInteger>(self.a004Options.count)) {
            return nil;
        }

        A004DeviceOption* option = self.a004Options[static_cast<NSUInteger>(row)];

        if ([tableColumn.identifier isEqualToString:@"selected"]) {
            NSButton* checkbox = [tableView makeViewWithIdentifier:tableColumn.identifier owner:self];
            if (checkbox == nil) {
                checkbox = [[NSButton alloc] initWithFrame:NSZeroRect];
                checkbox.identifier = tableColumn.identifier;
                checkbox.buttonType = NSButtonTypeSwitch;
                checkbox.title = @"";
                checkbox.controlSize = NSControlSizeSmall;
                checkbox.allowsMixedState = NO;
                checkbox.imagePosition = NSImageOnly;
            }

            checkbox.state = option.selected ? NSControlStateValueOn : NSControlStateValueOff;
            checkbox.enabled = option.selectable;
            checkbox.target = self;
            checkbox.action = @selector(toggleA004Option:);
            checkbox.tag = row;
            return checkbox;
        }

        NSTextField* cell = [tableView makeViewWithIdentifier:tableColumn.identifier owner:self];
        if (cell == nil) {
            cell = MakeTableCell(tableColumn.identifier);
        }

        if ([tableColumn.identifier isEqualToString:@"name"]) {
            cell.stringValue = option.name.length > 0 ? option.name : @"-";
            cell.textColor = option.selectable ? NSColor.labelColor : NSColor.systemRedColor;
        } else if ([tableColumn.identifier isEqualToString:@"address"]) {
            cell.stringValue = option.address.length > 0 ? option.address : @"-";
            cell.textColor = NSColor.labelColor;
        } else if ([tableColumn.identifier isEqualToString:@"rssi"]) {
            cell.stringValue = [NSString stringWithFormat:@"%ld", static_cast<long>(option.RSSI)];
            cell.textColor = NSColor.labelColor;
        } else if ([tableColumn.identifier isEqualToString:@"connectable"]) {
            cell.stringValue = option.connectable ? @"Yes" : @"No";
            cell.textColor = option.connectable ? NSColor.labelColor : NSColor.secondaryLabelColor;
        } else if ([tableColumn.identifier isEqualToString:@"state"]) {
            cell.stringValue = [self pairingOptionStateText:option];
            cell.textColor = option.selectable ? NSColor.secondaryLabelColor : NSColor.systemRedColor;
        } else {
            cell.stringValue = @"";
            cell.textColor = NSColor.labelColor;
        }

        return cell;
    }

    return nil;
}

- (void)tableViewSelectionDidChange:(NSNotification*)notification {
    if (notification.object == self.deviceTableView) {
        [self applySelectedScannedDeviceToInputs];
    }
}

@end

int main(int argc, const char* argv[]) {
    (void)argc;
    (void)argv;

    @autoreleasepool {
        NSApplication* app = [NSApplication sharedApplication];
        app.activationPolicy = NSApplicationActivationPolicyRegular;

        OrbBleMacOSDemoAppDelegate* delegate = [[OrbBleMacOSDemoAppDelegate alloc] init];
        app.delegate = delegate;
        [app run];
    }

    return 0;
}

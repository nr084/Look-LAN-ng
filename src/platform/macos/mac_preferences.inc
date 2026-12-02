- (void)addPreferenceItems:(NSMenu *)settings {
    NSMenuItem *format = [settings addItemWithTitle:[self tr:"MAC address format" ru:"Формат MAC-адресов"] action:nil keyEquivalent:@""];
    format.submenu = [[NSMenu alloc] initWithTitle:format.title];
    NSArray *examples = @[@"00:11:22:33:44:55", @"00-11-22-33-44-55", @"001122334455"];
    for (NSUInteger index=0; index<examples.count; ++index) {
        NSMenuItem *item = [format.submenu addItemWithTitle:examples[index] action:@selector(changeMACFormat:) keyEquivalent:@""];
        item.target = self;
        item.tag = (NSInteger)index;
        item.state = self.macFormat == index ? NSControlStateValueOn : NSControlStateValueOff;
    }
    NSMenuItem *ports = [settings addItemWithTitle:[self tr:"Default TCP ports…" ru:"Стандартные TCP-порты…"] action:@selector(editDefaultPorts:) keyEquivalent:@""];
    ports.target = self;
    NSMenuItem *interval = [settings addItemWithTitle:[self tr:"Monitoring interval…" ru:"Интервал мониторинга…"] action:@selector(editInterval:) keyEquivalent:@""];
    interval.target = self;
    NSMenuItem *floating = [settings addItemWithTitle:[self tr:"Keep window on top" ru:"Поверх других окон"] action:@selector(toggleFloating:) keyEquivalent:@""];
    floating.target = self;
    floating.state = self.floating ? NSControlStateValueOn : NSControlStateValueOff;
}

- (void)changeMACFormat:(NSMenuItem *)sender {
    self.macFormat = (NSUInteger)sender.tag;
    [self preferencesChanged];
    [self menu];
    [self refreshRows];
}

- (void)hostCell:(size_t)index column:(unsigned)column output:(char *)output capacity:(size_t)capacity {
    desktop_cell(&app,index,column,output,capacity);
    if (column!=3 || !self.macFormat) return;
    char *write = output;
    for (const char *read=output; *read; ++read) {
        if (*read!=':') *write++=*read;
        else if(self.macFormat==1) *write++='-';
    }
    *write=0;
}

- (NSString *)prompt:(NSString *)title value:(NSString *)value hint:(NSString *)hint {
    NSAlert *alert = [NSAlert new];
    alert.messageText = title;
    [alert addButtonWithTitle:[self tr:"OK" ru:"Готово"]];
    [alert addButtonWithTitle:[self tr:"Cancel" ru:"Отмена"]];
    NSTextField *field = [[NSTextField alloc] initWithFrame:NSMakeRect(0,0,390,24)];
    field.placeholderString=hint;
    field.stringValue=value;
    alert.accessoryView=field;
    alert.window.initialFirstResponder=field;
    return [alert runModal]==NSAlertFirstButtonReturn && !self.terminating ? field.stringValue : nil;
}

- (void)applyDefaultPorts:(desktop_app_t *)area {
    if (!self.defaultPorts.length || area->profile_path[0]) return;
    const char *value=self.defaultPorts.UTF8String;
    size_t count=0;
    if(ports_parse(value,strlen(value),area->profile.ports,65535,&count))area->profile.port_count=count;
}

- (void)editDefaultPorts:(id)sender {
    (void)sender;
    NSString *value=[self prompt:[self tr:"Default TCP ports" ru:"Стандартные TCP-порты"] value:self.defaultPorts hint:@"22, 80, 443, 8000-8010"];
    if(!value)return;
    const char *bytes=value.UTF8String;
    uint16_t *ports=calloc(65535,sizeof(*ports));size_t count=0;
    BOOL valid=ports && (!*bytes || ports_parse(bytes,strlen(bytes),ports,65535,&count));
    free(ports);
    if(!valid){[self message:[self tr:"Invalid TCP port list." ru:"Некорректный список TCP-портов."]];return;}
    self.defaultPorts=value;
    if(!value.length && !primary.profile_path[0]){
        profile_t *defaults=malloc(sizeof(*defaults));
        if(defaults){profile_defaults(defaults);primary.profile.port_count=defaults->port_count;memcpy(primary.profile.ports,defaults->ports,defaults->port_count*sizeof(uint16_t));free(defaults);}
    }
    [self applyDefaultPorts:&primary];[self preferencesChanged];
}

- (void)editInterval:(id)sender {
    (void)sender;
    NSString *value=[self prompt:[self tr:"Monitoring interval in seconds (5–3600)" ru:"Интервал мониторинга в секундах (5–3600)"] value:@(self.monitorSeconds ?: app.profile.monitor_interval_sec).stringValue hint:@"30"];
    if(!value)return;
    NSScanner *scanner=[NSScanner scannerWithString:value];NSInteger seconds;
    if(![scanner scanInteger:&seconds] || !scanner.isAtEnd || seconds<5 || seconds>3600){
        [self message:[self tr:"Enter 5–3600 seconds." ru:"Введите от 5 до 3600 секунд."]];return;
    }
    self.monitorSeconds=(unsigned)seconds;
    app.profile.monitor_interval_sec=self.monitorSeconds;
    [self preferencesChanged];
}

- (void)toggleFloating:(id)sender {
    (void)sender;self.floating=!self.floating;
    self.window.level=self.floating ? NSFloatingWindowLevel:NSNormalWindowLevel;
    [self preferencesChanged];[self menu];
}

- (BOOL)applicationShouldHandleReopen:(NSApplication *)sender hasVisibleWindows:(BOOL)visible {
    (void)sender;(void)visible;[self.window makeKeyAndOrderFront:nil];return YES;
}

- (NSMenu *)applicationDockMenu:(NSApplication *)sender {
    (void)sender;
    NSMenu *menu=[NSMenu new];
    NSMenuItem *show=[menu addItemWithTitle:[self tr:"Show window" ru:"Показать окно"] action:@selector(showDockWindow:) keyEquivalent:@""];
    show.target=self;
    NSMenuItem *monitor=[menu addItemWithTitle:app.monitoring ?
        [self tr:"Stop monitoring" ru:"Остановить мониторинг"] :
        [self tr:"Start monitoring" ru:"Начать мониторинг"] action:@selector(monitoring:) keyEquivalent:@""];
    monitor.target=self;
    return menu;
}

- (void)showDockWindow:(id)sender {
    (void)sender;[NSApp activateIgnoringOtherApps:YES];[self.window makeKeyAndOrderFront:nil];
}

- (void)about:(id)sender {
    (void)sender;
    NSAlert *alert=[NSAlert new];
    alert.icon=NSApp.applicationIconImage;
    alert.messageText=@"Look@LAN-ng " @APP_VERSION @" · Universal arm64 + x86_64";
    alert.informativeText=[NSString stringWithFormat:@"%@: %@\n%@: %@\n%@: %@\n© nr084, %@",
        [self tr:"Compiler" ru:"Компилятор"], @APP_COMPILER,
        [self tr:"Build date (UTC)" ru:"Дата сборки (UTC)"], @APP_BUILD_DATE,
        [self tr:"MAC address database" ru:"База MAC-адресов"], @APP_OUI, @APP_BUILD_YEAR];
    [alert addButtonWithTitle:[self tr:"Close" ru:"Закрыть"]];
    [alert addButtonWithTitle:@"GitHub"];
    [alert addButtonWithTitle:[self tr:"Copy details" ru:"Копировать сведения"]];
    NSModalResponse result=[alert runModal];
    if(result==NSAlertSecondButtonReturn)
        [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"https://github.com/nr084/Look-LAN-ng"]];
    if(result==NSAlertThirdButtonReturn){
        NSPasteboard *pasteboard=NSPasteboard.generalPasteboard;
        [pasteboard clearContents];
        [pasteboard setString:[NSString stringWithFormat:@"%@\n%@\nhttps://github.com/nr084/Look-LAN-ng",
            alert.messageText,alert.informativeText] forType:NSPasteboardTypeString];
    }
}

- (void)clearAreaPortChecks {
    NSString *prefix=[NSString stringWithFormat:@"%@/%zu/",self.activeArea ?: @"",app.selected];
    for(NSString *key in self.portChecks.allKeys)
        if([key hasPrefix:prefix])[self.portChecks removeObjectForKey:key];
}

- (NSString *)portKey:(uint32_t)ip {
    return [NSString stringWithFormat:@"%@/%zu/%u",self.activeArea ?: @"",app.selected,ip];
}

- (void)checkPortsForHost:(uint32_t)ip {
    NSString *input=[self prompt:[self tr:"Check TCP ports" ru:"Проверить TCP-порты"] value:self.defaultPorts hint:@"22, 80, 443, 8000-8010"];
    if(!input.length || app.scanning || app.monitoring || app.tools || app.io)return;
    profile_t *saved=malloc(sizeof(*saved));
    uint16_t *ports=calloc(65535,sizeof(*ports));
    if(!saved || !ports){free(saved);free(ports);return;}
    size_t count=0;const char *bytes=input.UTF8String;
    if(!ports_parse(bytes,strlen(bytes),ports,65535,&count)){
        free(saved);free(ports);
        [self message:[self tr:"Invalid TCP port list." ru:"Некорректный список TCP-портов."]];return;
    }
    *saved=app.profile;
    memcpy(app.profile.ports,ports,count*sizeof(*ports));app.profile.port_count=count;
    BOOL started=desktop_single(&app,ip);
    app.profile=*saved;free(saved);free(ports);
    if(started){
        self.portChecks[[self portKey:ip]]=input;
        [self.detailTabs selectTabViewItemAtIndex:1];[self refreshRows];
    }else [self message:text(app.error)];
}

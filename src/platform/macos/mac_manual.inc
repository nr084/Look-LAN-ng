- (void)showArea:(NSString *)key {
    desktop_app_t *next=key ? self.manualAreas[key].pointerValue : &primary;
    if(!next || next==active)return;
    self.areaFilters[self.activeArea ?: @""]=self.filter.stringValue;
    self.activeArea=key;
    active=next;
    self.filter.stringValue=self.areaFilters[key ?: @""] ?: @"";
    [self.table deselectAll:nil];[self.visible removeAllObjects];
    self.logSequence=UINT64_MAX;
    [self populateInterfaces];[self refreshRows];
}

- (BOOL)closeAreas {
    BOOL closed=desktop_close(&primary);
    for(NSValue *entry in self.manualAreas.allValues)
        if(!desktop_close(entry.pointerValue))closed=NO;
    if(closed){
        for(NSValue *entry in self.manualAreas.allValues)free(entry.pointerValue);
        [self.manualAreas removeAllObjects];active=&primary;
    }
    return closed;
}

- (BOOL)manualRangeValue:(ipv4_range_t *)range {
    NSString *candidate=self.manualMode.selectedSegment==1 ? self.manualCIDR.stringValue :
        [NSString stringWithFormat:@"%@-%@",self.manualStart.stringValue,self.manualEnd.stringValue];
    const char *bytes=candidate.UTF8String;
    uint32_t first,last;
    if(self.manualMode.selectedSegment==0){
        const char *start=self.manualStart.stringValue.UTF8String,*end=self.manualEnd.stringValue.UTF8String;
        if(!ipv4_parse(start,strlen(start),&first) || !ipv4_parse(end,strlen(end),&last) || first>last)return NO;
    }else if(![candidate containsString:@"/"])return NO;
    return range_parse(bytes,strlen(bytes),range) &&
           !(range->first<=0xefffffff && range->last>=0xe0000000) &&
           (uint64_t)range->last-range->first+1<=DESKTOP_HOSTS;
}

- (void)updateManualFields:(id)field {
    if(!self.manualMode)return;
    if(field==self.manualEnd)self.manualEndEdited=YES;
    if(field==self.manualStart && !self.manualEndEdited && self.manualMode.selectedSegment==0){
        NSString *start=self.manualStart.stringValue;
        NSArray<NSString *> *parts=[start componentsSeparatedByString:@"."];
        self.manualEnd.stringValue=start;
        if(parts.count==4){
            NSString *prefix=[[parts subarrayWithRange:NSMakeRange(0,3)] componentsJoinedByString:@"."];
            NSString *suggestion=[prefix stringByAppendingString:@".254"];
            const char *bytes=suggestion.UTF8String;
            uint32_t ip;
            if(ipv4_parse(bytes,strlen(bytes),&ip))self.manualEnd.stringValue=suggestion;
        }
    }
    BOOL cidr=self.manualMode.selectedSegment==1;
    self.manualStart.enabled=self.manualEnd.enabled=!cidr;self.manualCIDR.enabled=cidr;
    ipv4_range_t range;
    BOOL valid=[self manualRangeValue:&range];
    self.manualCount.stringValue=valid ? [NSString stringWithFormat:@"%@: %llu",
        [self tr:"Targets" ru:"Целей"],(unsigned long long)((uint64_t)range.last-range.first+1)] :
        [self tr:"Enter a valid IPv4 range or CIDR (up to 65,536 hosts, no multicast)." ru:"Укажите IPv4-диапазон или CIDR (до 65 536 узлов, без multicast)."];
    self.manualSubmit.enabled=valid;
    self.manualCount.textColor=valid ? NSColor.secondaryLabelColor:NSColor.systemRedColor;
}

- (void)manualModeChanged:(id)sender {
    (void)sender;[self updateManualFields:nil];
    [self.manualMode.window makeFirstResponder:self.manualMode.selectedSegment==1 ? self.manualCIDR:self.manualStart];
}

- (NSString *)networkCommand:(NSString *)executable arguments:(NSArray<NSString *> *)arguments {
    NSTask *task=[NSTask new];
    task.executableURL=[NSURL fileURLWithPath:executable];
    task.arguments=arguments;
    NSPipe *pipe=[NSPipe pipe];
    task.standardOutput=pipe;
    task.standardError=NSFileHandle.fileHandleWithNullDevice;
    if(![task launchAndReturnError:NULL])return nil;
    NSData *data=[pipe.fileHandleForReading readDataToEndOfFile];
    [task waitUntilExit];
    if(task.terminationStatus)return nil;
    return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
}

- (NSString *)routeInterface:(uint32_t)address {
    char ip[32];ipv4_format(address,ip,sizeof(ip));
    NSString *output=[self networkCommand:@"/sbin/route" arguments:@[@"-n",@"get",@"-inet",text(ip)]];
    for(NSString *line in [output componentsSeparatedByString:@"\n"]){
        NSString *trimmed=[line stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if([trimmed hasPrefix:@"interface:"]){
            NSString *interface=[[trimmed substringFromIndex:10] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
            if([interface isEqualToString:@"lo0"]){
                for(size_t i=0;i<primary.interface_count;++i)
                    if(primary.interfaces[i].ip==address)return text(primary.interfaces[i].name);
            }
            return interface;
        }
    }
    return nil;
}

// The longest-prefix result can only change at a route's start or the
// address immediately after its end. Check those points, including host routes.
- (NSArray<NSNumber *> *)routingBoundaries:(ipv4_range_t)range {
    NSMutableSet<NSNumber *> *points=[NSMutableSet setWithArray:@[@(range.first),@(range.last)]];
    NSString *table=[self networkCommand:@"/usr/sbin/netstat" arguments:@[@"-rn",@"-f",@"inet"]];
    if(!table)return nil;
    NSCharacterSet *whitespace=NSCharacterSet.whitespaceCharacterSet;
    for(NSString *line in [table componentsSeparatedByString:@"\n"]){
        NSString *route=[[[line stringByTrimmingCharactersInSet:whitespace] componentsSeparatedByCharactersInSet:whitespace] firstObject];
        if(!route.length || ![[NSCharacterSet decimalDigitCharacterSet] characterIsMember:[route characterAtIndex:0]])continue;
        NSArray<NSString *> *parts=[route componentsSeparatedByString:@"/"];
        NSMutableArray<NSString *> *octets=[[parts[0] componentsSeparatedByString:@"."] mutableCopy];
        NSUInteger octetCount=octets.count;
        if(octetCount>4 || parts.count>2)return nil;
        while(octets.count<4)[octets addObject:@"0"];
        unsigned prefix=(unsigned)(octetCount*8);
        if(parts.count==2){
            NSScanner *scanner=[NSScanner scannerWithString:parts[1]];
            NSInteger bits;
            if(![scanner scanInteger:&bits] || !scanner.isAtEnd || bits<0 || bits>32)return nil;
            prefix=(unsigned)bits;
        }
        const char *address=[octets componentsJoinedByString:@"."].UTF8String;
        uint32_t ip;
        if(!ipv4_parse(address,strlen(address),&ip))return nil;
        uint32_t mask=prefix ? UINT32_MAX << (32-prefix):0;
        uint32_t first=ip & mask;
        uint64_t after=(uint64_t)(first | ~mask)+1;
        if(first>=range.first && first<=range.last)[points addObject:@(first)];
        if(after>=range.first && after<=range.last)[points addObject:@(after)];
    }
    return points.allObjects;
}

- (void)manualRange:(id)sender {
    (void)sender;
    NSAlert *alert=[NSAlert new];alert.messageText=[self tr:"Scan IP range" ru:"Сканировать диапазон"];
    self.manualSubmit=[alert addButtonWithTitle:[self tr:"Scan" ru:"Сканировать"]];[alert addButtonWithTitle:[self tr:"Cancel" ru:"Отмена"]];
    self.manualMode=[NSSegmentedControl segmentedControlWithLabels:@[[self tr:"From / To" ru:"От / До"],[self tr:"Subnet (CIDR)" ru:"Подсеть (CIDR)"]] trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(manualModeChanged:)];
    self.manualMode.selectedSegment=0;self.manualEndEdited=NO;
    self.manualStart=[[NSTextField alloc] initWithFrame:NSMakeRect(0,0,390,24)];
    self.manualEnd=[[NSTextField alloc] initWithFrame:self.manualStart.frame];
    self.manualCIDR=[[NSTextField alloc] initWithFrame:self.manualStart.frame];
    self.manualStart.placeholderString=@"192.168.1.1";self.manualEnd.placeholderString=@"192.168.1.254";self.manualCIDR.placeholderString=@"192.168.1.0/24";
    self.manualStart.delegate=self;self.manualEnd.delegate=self;self.manualCIDR.delegate=self;
    self.manualCount=[NSTextField labelWithString:@""];
    NSPopUpButton *routes=[[NSPopUpButton alloc] initWithFrame:self.manualStart.frame pullsDown:NO];
    [routes addItemWithTitle:[self tr:"Automatically (macOS route)" ru:"Автоматически (по маршруту macOS)"]];
    for(size_t i=0;i<primary.interface_count;++i)[routes addItemWithTitle:text(primary.interfaces[i].name)];
    alert.accessoryView=[self alertFormWithLabels:@[[self tr:"Mode" ru:"Режим"],
        [self tr:"From" ru:"От"],[self tr:"To" ru:"До"],@"CIDR",
        [self tr:"Interface" ru:"Интерфейс"],@""]
        controls:@[self.manualMode,self.manualStart,self.manualEnd,self.manualCIDR,routes,self.manualCount]
        width:500 labelWidth:112];
    alert.window.initialFirstResponder=self.manualStart;
    ipv4_range_t range;[self updateManualFields:nil];
    while([alert runModal]==NSAlertFirstButtonReturn && !self.terminating){
        if(![self manualRangeValue:&range]){NSBeep();continue;}
        NSString *target=self.manualMode.selectedSegment==1 ? self.manualCIDR.stringValue :
            [NSString stringWithFormat:@"%@-%@",self.manualStart.stringValue,self.manualEnd.stringValue];
        NSString *route=routes.indexOfSelectedItem>0 ? routes.titleOfSelectedItem:nil;
        uint64_t count=(uint64_t)range.last-range.first+1;
        if(count>4096){
            NSAlert *confirm=[NSAlert new];
            confirm.messageText=[NSString stringWithFormat:@"%@ %llu?",[self tr:"Scan this many targets:" ru:"Проверить столько адресов:"],(unsigned long long)count];
            [confirm addButtonWithTitle:[self tr:"Scan" ru:"Сканировать"]];[confirm addButtonWithTitle:[self tr:"Cancel" ru:"Отмена"]];
            if([confirm runModal]!=NSAlertFirstButtonReturn)continue;
        }
        [self startManual:target range:&range selectedRoute:route];break;
    }
    self.manualMode=nil;self.manualStart=nil;self.manualEnd=nil;self.manualCIDR=nil;self.manualCount=nil;self.manualSubmit=nil;
}

- (void)single:(id)sender {
    (void)sender;
    NSString *target=[self prompt:[self tr:"Scan host" ru:"Сканировать узел"] value:@"" hint:[self tr:"Host name or IPv4" ru:"Имя узла или IPv4"]];
    if(!target.length)return;
    const char *bytes=target.UTF8String;uint32_t ip;
    if(ipv4_parse(bytes,strlen(bytes),&ip)){
        if((ip & 0xf0000000u)==0xe0000000u){[self message:[self tr:"Multicast addresses are not host targets." ru:"Адрес multicast не является адресом узла."]];return;}
        ipv4_range_t range={ip,ip};[self startManual:target range:&range selectedRoute:nil];
    }else {
        // Use the system resolver away from the GUI thread, then pick the route
        // for the resolved address instead of binding DNS to the selected NIC.
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
            struct addrinfo hints={0},*result=NULL;
            hints.ai_family=AF_INET;hints.ai_socktype=SOCK_STREAM;
            uint32_t resolved=0;
            if(!getaddrinfo(target.UTF8String,NULL,&hints,&result) && result){
                resolved=ntohl(((struct sockaddr_in *)result->ai_addr)->sin_addr.s_addr);
                freeaddrinfo(result);
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                if(self.terminating)return;
                if(!resolved || (resolved & 0xf0000000u)==0xe0000000u){
                    [self message:[self tr:"No unicast IPv4 address found." ru:"Не найден IPv4-адрес узла."]];return;
                }
                ipv4_range_t range={resolved,resolved};
                [self startManual:target range:&range selectedRoute:nil];
            });
        });
    }
}

- (void)startManual:(NSString *)target range:(const ipv4_range_t *)range selectedRoute:(NSString *)selectedRoute {
    NSString *route=[self routeInterface:range->first];
    NSArray<NSNumber *> *boundaries=range->first==range->last ? @[@(range->first)] : [self routingBoundaries:*range];
    BOOL consistent=route.length && boundaries.count;
    for(NSNumber *point in boundaries){
        if(!consistent)break;
        NSString *actual=[self routeInterface:point.unsignedIntValue];
        consistent=[route isEqualToString:actual];
    }
    if(!consistent || (selectedRoute && ![selectedRoute isEqualToString:route])){
        [self message:[self tr:"The route could not be verified on one interface. Split the range or select its routed interface." ru:"Не удалось подтвердить маршрут через один интерфейс. Разбейте диапазон или выберите интерфейс по маршруту."]];
        return;
    }
    if(!route.length)return;
    NSString *key=[NSString stringWithFormat:@"%@ · %@",target,route];
    desktop_app_t *area=self.manualAreas[key].pointerValue;
    BOOL newArea=!area;
    if(newArea){
        if(self.manualAreas.count>=12){[self message:[self tr:"This session already has 12 manual scans." ru:"В этой сессии уже 12 ручных областей."]];return;}
        area=calloc(1,sizeof(*area));
        if(!area)return;
        if(!desktop_init(area,self.systemLanguage.UTF8String)){free(area);return;}
        area->settings[0]=0;area->profiles_directory[0]=0;area->auto_profile=false;
        desktop_language(area,primary.language,self.systemLanguage.UTF8String);
        size_t index=0;while(index<area->interface_count && strcmp(area->interfaces[index].name,route.UTF8String))++index;
        if(!desktop_select(area,index)){self.manualAreas[key]=[NSValue valueWithPointer:area];[self message:[self tr:"The routed interface is unavailable." ru:"Интерфейс маршрута недоступен."]];return;}
    }
    [self applyDefaultPorts:area];
    char first[32],last[32],scope[80];
    ipv4_format(range->first,first,sizeof(first));ipv4_format(range->last,last,sizeof(last));
    snprintf(scope,sizeof(scope),"%s-%s",first,last);
    BOOL started=desktop_start(area,scope);
    if(started || newArea)self.manualAreas[key]=[NSValue valueWithPointer:area];
    if(!started){[self message:text(area->error[0] ? area->error:"Scan could not start")];return;}
    [self showArea:key];[self clearAreaPortChecks];
}

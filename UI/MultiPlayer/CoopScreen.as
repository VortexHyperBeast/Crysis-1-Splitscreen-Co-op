// Co-op screen in place of Create Game. CCoopMenu fills the starts and the
// address; hosting reuses the original StartServer flow with one start.
// In the in-game menu, _root.CoopLobby turns it into the lobby (CCoopLobby).
stop();
var lobby = _root.CoopLobby == true;
var DefaultPort = 64087;
var startInfo = new Object();
var shownStart = undefined;
var difficultyNames = ["","","","",""];
var hostDifficulty = 2;
// CCoopMenu::ProvideTexts sets _root.CoopTexts (key, char 31, text, char 30)
// in the game's language before this screen opens.
var textTable = undefined;
// The layout narrows the buttons to the text fields' width; their text keeps
// its own width and stays centered.
keepButtonText = function(button)
{
   var text = button.Text;
   var center = text._x + text._width / 2;
   text._xscale = 10000 / button._xscale;
   text._x = center - text._width / 2;
};
T = function(key)
{
   if(textTable == undefined && _root.CoopTexts != undefined)
   {
      textTable = new Object();
      var entries = _root.CoopTexts.split(String.fromCharCode(30));
      var i = 0;
      while(i < entries.length)
      {
         var pair = entries[i].split(String.fromCharCode(31));
         if(pair.length == 2)
         {
            textTable[pair[0]] = pair[1];
         }
         i++;
      }
   }
   var text = textTable != undefined ? textTable[key] : undefined;
   return text != undefined ? text : key;
};
Fmt = function(key, first, second)
{
   return T(key).split("{0}").join(first).split("{1}").join(second);
};
MaxPlayers.Init(4,2,4,1);
applyTexts = function()
{
   var labels = Labels.Colorset;
   labels.HostTitle.text = T("host_title");
   labels.FriendlyFireLabel.text = T("friendly_fire");
   labels.FriendlyFireHint.text = T("ff_hint");
   labels.ShowKillsLabel.text = T("show_kills");
   labels.ShowKillsHint.text = T("show_kills_hint");
   labels.DifficultyLabel.text = T("difficulty");
   labels.AddressLabel.text = T("your_address");
   labels.JoinTitle.text = T("join_title");
   labels.JoinAddressLabel.text = T("ip_address");
   labels.Hint.text = T("host_hint");
   labels.StartTitle.text = T("select_chapter");
   labels.ListHeader.text = T("campaign");
   labels.DetailHeader.text = T("details");
   labels.DescriptionTitle.text = T("description");
   Btn_Host.strTextToShow = T("btn_host");
   Btn_Join.strTextToShow = T("btn_connect");
   Btn_Host.updateText();
   Btn_Join.updateText();
   keepButtonText(Btn_Host);
   keepButtonText(Btn_Join);
   Difficulty.clearOptions();
   for(var difficulty = 1; difficulty <= 4; difficulty++)
   {
      difficultyNames[difficulty] = T("diff_" + difficulty);
      Difficulty.addOption(difficultyNames[difficulty],difficulty);
   }
   Difficulty.setDefaultText(difficultyNames[hostDifficulty]);
};
applyTexts();
// The open list must cover the fields and labels beneath it.
Difficulty.swapDepths(1000);
Difficulty.selectOption = function(name, level)
{
   this._parent.coopSetDifficulty(level);
   // Reuse the campaign's profile setting and original difficulty configs.
   fscommand("SetDifficulty",level);
   fscommand("SaveProfile");
};
FriendlyFire.gotoAndStop("off");
FriendlyFire.onRelease = function()
{
   this.gotoAndStop(this._currentframe >= 16 ? "off" : "on");
};
// A profile setting like the difficulty; CCoopMenu passes it to the server.
ShowKills.gotoAndStop("off");
ShowKills.onRelease = function()
{
   this._parent.coopSetShowKills(this._currentframe < 16);
   fscommand("CoopShowKills",this._currentframe >= 16 ? "1" : "0");
   fscommand("SaveProfile");
};
Input.Colorset.PasswordText.password = true;
JoinInput.Colorset.PasswordText.password = true;
JoinInput.Colorset.ServerNameText.maxChars = 64;
JoinInput.Colorset.ServerNameText.restrict = "0-9.:a-zA-Z\\-";
if(_root.CoopJoinAddress != undefined)
{
   JoinInput.Colorset.ServerNameText.text = _root.CoopJoinAddress;
}
else
{
   JoinInput.Colorset.ServerNameText.text = "";
}
JoinInput.Colorset.PasswordText.text = "";
Labels.Colorset.HostAddress.text = "";
setDetails = function(id)
{
   var info = startInfo[id];
   var rows = info ? info.details.split("|") : new Array();
   if(info && info.playable)
   {
      rows.push(Fmt("detail_difficulty",difficultyNames[hostDifficulty]));
   }
   var i = 1;
   while(i <= 7)
   {
      Labels.Colorset["Detail" + i].text = rows[i - 1] != undefined ? rows[i - 1] : "";
      i++;
   }
   Labels.Colorset.Description.text = info ? info.description : "";
   shownStart = id;
};
coopSetDifficulty = function(level)
{
   hostDifficulty = Number(level);
   if(hostDifficulty < 1 || hostDifficulty > 4 || isNaN(hostDifficulty))
   {
      hostDifficulty = 2;
   }
   Difficulty.setDefaultText(difficultyNames[hostDifficulty]);
   _root.selectedOptions.Difficulty = difficultyNames[hostDifficulty];
   if(shownStart != undefined)
   {
      setDetails(shownStart);
   }
};
coopSetShowKills = function(show)
{
   ShowKills.gotoAndStop(show == true || show == "1" || show == 1 ? "on" : "off");
};
coopSetStart = function(id, details, description, playable)
{
   var info = new Object();
   info.details = details;
   info.description = description;
   info.playable = playable;
   startInfo[id] = info;
};
coopSetAddress = function(address)
{
   Labels.Colorset.HostAddress.text = address;
};
selectedStart = function()
{
   if(_root.selectedSide != 0 || _root.m_selectedIndex < 0)
   {
      return undefined;
   }
   return _root.m_gamesArray[_root.m_selectedIndex];
};
showError = function(text)
{
   _root.showErrorMessage("Box1");
   _root.setErrorText(text);
};
hasText = function(text)
{
   var i = 0;
   while(i < text.length)
   {
      if(text.charAt(i) != " ")
      {
         return true;
      }
      i++;
   }
   return false;
};
host = function()
{
   var start = selectedStart();
   if(!start)
   {
      showError(T("err_select"));
      return undefined;
   }
   if(!startInfo[start.fileName].playable)
   {
      showError(startInfo[start.fileName].description);
      return undefined;
   }
   // The name only labels the game; nobody should be stopped by it.
   if(!hasText(Input.Colorset.ServerNameText.text))
   {
      Input.Colorset.ServerNameText.text = "CO-OP";
   }
   if(Input.Colorset.PasswordText.text.indexOf(" ") >= 0 || Input.Colorset.PasswordText.text.indexOf("\"") >= 0)
   {
      showError(T("err_password"));
      return undefined;
   }
   // The original start flow reads the whole rotation; the last entry is the start.
   _root.SelectedCreateGameMode = "InstantAction";
   _root.mp_rotationsArray = new Array();
   _root.addRotationLevel(start.fileName,start.descName);
   if(!_root.setServerList())
   {
      return undefined;
   }
   _parent.gotoAndPlay("close");
   setGlobalSettings();
   fscommand("StartServer");
};
join = function()
{
   var address = JoinInput.Colorset.ServerNameText.text;
   while(address.charAt(0) == " ")
   {
      address = address.substr(1);
   }
   while(address.length > 0 && address.charAt(address.length - 1) == " ")
   {
      address = address.substr(0,address.length - 1);
   }
   if(!hasText(address))
   {
      showError(T("err_join_address"));
      return undefined;
   }
   _root.CoopJoinAddress = address;
   if(address.indexOf(":") < 0)
   {
      address += ":" + DefaultPort;
   }
   _root.MPServer_Password = JoinInput.Colorset.PasswordText.text;
   fscommand("ConnectToServerIP",address);
};
onCoopButton = function(name)
{
   if(lobby)
   {
      // CCoopLobby sends it; the server's answer changes the label.
      _root.CoopLobbyToggle = true;
   }
   else if(name == "Btn_Host")
   {
      host();
   }
   else if(name == "Btn_Join")
   {
      join();
   }
};
onEnterFrame = function()
{
   // The texts normally arrive before the screen opens.
   if(textTable == undefined && _root.CoopTexts != undefined)
   {
      applyTexts();
      shownStart = undefined;
   }
   // A double click adds the start to the rotation, which moves the selection there.
   if(_root.selectedSide == 1)
   {
      var added = _root.mp_rotationsArray[_root.mp_rotationsArray.length - 1];
      _root.mp_rotationsArray = new Array();
      _root.selectedSide = 0;
      var i = 0;
      while(i < _root.m_gamesArray.length)
      {
         if(added && _root.m_gamesArray[i].fileName == added.fileName)
         {
            _root.m_selectedIndex = i;
         }
         i++;
      }
      _root.updateLevelLists();
   }
   if(_root.m_selectedIndex < 0 && _root.m_gamesArray.length > 0 && ProfileList.ToggleRadio)
   {
      _root.m_curFileIndex = 0;
      ProfileList.ToggleRadio(1);
   }
   var start = selectedStart();
   if(start && start.fileName != shownStart)
   {
      setDetails(start.fileName);
   }
};
setGlobalSettings = function()
{
   _root.clearGlobalSettings();
   _root.addGlobalSettings("ServerName",Input.Colorset.ServerNameText.text);
   _root.addGlobalSettings("ServerPassword",Input.Colorset.PasswordText.text);
   _root.addGlobalSettings("MaximumPlayers",MaxPlayers.m_value);
   _root.addGlobalSettings("ch_FriendlyFire",FriendlyFire._currentframe >= 16);
   _root.addGlobalSettings("FriendlyFireDamageRatio",100);
   fscommand("GetGlobalSettings");
};
retrieveGlobalSettings = function()
{
   var key;
   var value;
   for(index in _root.m_backKeys)
   {
      key = _root.m_backKeys[index];
      value = _root.m_backValues[index];
      if(key == "ServerName")
      {
         Input.Colorset.ServerNameText.text = value;
      }
      else if(key == "ServerPassword")
      {
         Input.Colorset.PasswordText.text = value;
      }
      else if(key == "MaximumPlayers" && MaxPlayers.setValue)
      {
         MaxPlayers.setValue(Math.min(4,Math.max(2,Number(value))));
      }
      else if(key == "ch_FriendlyFire")
      {
         FriendlyFire.gotoAndStop(value == "1" ? "on" : "off");
      }
   }
};
showLobby = function()
{
   var backdrop = _root.Root.MainMenu.createEmptyMovieClip("CoopLobbyBackdrop",-16384);
   backdrop.beginFill(0x000000,100);
   backdrop.moveTo(-10000,-10000);
   backdrop.lineTo(10000,-10000);
   backdrop.lineTo(10000,10000);
   backdrop.lineTo(-10000,10000);
   backdrop.lineTo(-10000,-10000);
   backdrop.endFill();
   var texts = Labels.Colorset;
   var hidden = [ProfileList,ScrollBar,MaxPlayers,FriendlyFire,ShowKills,Difficulty,JoinFrame,JoinInput,Btn_Join,texts.PlayersLabel,texts.AddressLabel,
      texts.DifficultyLabel,
      texts.FriendlyFireLabel,texts.FriendlyFireHint,texts.ShowKillsLabel,texts.ShowKillsHint,
      texts.HostAddress,texts.JoinTitle,texts.JoinAddressLabel,texts.JoinPasswordLabel];
   var i = 0;
   while(i < hidden.length)
   {
      hidden[i]._visible = false;
      i++;
   }
   texts.HostTitle.text = T("lobby");
   texts.NameLabel.text = T("chapter");
   texts.PasswordLabel.text = T("ready_count");
   texts.StartTitle.text = T("players_title");
   texts.ListHeader.text = T("player");
   texts.DetailHeader.text = T("status");
   texts.AddressLabel._y = 247;
   texts.HostAddress._y = 247;
   texts.Hint._y = 337;
   texts.Hint.text = T("lobby_fetching");
   var fields = [Input.Colorset.ServerNameText,Input.Colorset.PasswordText];
   i = 0;
   while(i < fields.length)
   {
      fields[i].password = false;
      fields[i].type = "dynamic";
      fields[i].selectable = false;
      fields[i].text = "";
      i++;
   }
   Btn_Host.strTextToShow = T("btn_ready");
   Btn_Host._y = 287;
   Btn_Host.updateText();
};
coopLobbyState = function(start, description, address, rows, selfReady)
{
   var texts = Labels.Colorset;
   var states = [T("state_loading"),T("state_waiting"),T("state_ready")];
   var list = rows.length > 0 ? rows.split(String.fromCharCode(30)) : new Array();
   var ready = 0;
   var loading = 0;
   var i = 0;
   while(i < 7)
   {
      var row = i < list.length ? list[i].split(String.fromCharCode(31)) : undefined;
      if(i < 4)
      {
         texts["LobbyName" + (i + 1)].text = !row ? "" : row[0].length > 0 ? row[0] : Fmt("player_n",String(i + 1));
      }
      texts["Detail" + (i + 1)].text = row ? states[Number(row[1])] : "";
      if(row && Number(row[1]) == 2)
      {
         ready++;
      }
      if(row && Number(row[1]) == 0)
      {
         loading++;
      }
      i++;
   }
   Input.Colorset.ServerNameText.text = start;
   Input.Colorset.PasswordText.text = ready + " / " + list.length;
   texts.Description.text = description;
   texts.AddressLabel._visible = texts.HostAddress._visible = address.length > 0;
   texts.HostAddress.text = address;
   Btn_Host.strTextToShow = T(selfReady ? "btn_not_ready" : "btn_ready");
   Btn_Host.updateText();
   // Always say what happens next, in the order a first-time player needs it.
   var hint;
   if(list.length < 2 && !selfReady && address.length > 0)
   {
      hint = Fmt("hint_wait_friend",address);
   }
   else if(loading > 0)
   {
      hint = T("hint_loading");
   }
   else if(!selfReady)
   {
      hint = T("hint_press_ready");
   }
   else
   {
      hint = T("hint_wait_ready");
   }
   texts.Hint.text = hint + "\n" + T("hint_leave");
};
if(lobby)
{
   // The LAN page has no Create Game button while connected, so Back cannot
   // lead there. Keep one scoped back callback and remove it on destruction.
   var stay = function() {};
   _root.addBackCall(stay);
   onUnload = function()
   {
      var calls = _root.m_functionStack;
      var i = calls.length - 1;
      while(i >= 0)
      {
         if(calls[i] == stay)
         {
            calls.splice(i,1);
         }
         i--;
      }
      var back = _parent._parent._parent.MultiPlayer.BackBtn;
      back._visible = true;
      back.enabled = true;
      _parent._parent._parent.GameLobby_M._visible = true;
   };
   onEnterFrame = function()
   {
      // Selecting Multiplayer plays a sidebar animation which can reset the
      // section after the lobby opens. Keep its LAN frame while this clip lives.
      var section = _root.Root.MainMenu.MultiPlayer;
      if(_root.CoopLobby != true)
      {
         section.GameLobby_M._visible = true;
         var oldBack = section.MultiPlayer.BackBtn;
         oldBack._visible = true;
         oldBack.enabled = true;
         delete this.onEnterFrame;
         return;
      }
      if(section._visible && section.MultiPlayer._currentframe != 27)
      {
         section.MultiPlayer.gotoAndStop("3jump");
      }
      // Entering 3jump starts the original LAN browser. Its movie must stay
      // hidden while the co-op lobby occupies the same area.
      section.GameLobby_M._visible = false;
      var back = _parent._parent._parent.MultiPlayer.BackBtn;
      back._visible = false;
      back.enabled = false;
   };
   showLobby();
}
else
{
   _root.m_selectedIndex = -1;
   _root.selectedSide = 0;
   fscommand("CreateGameOpened");
   fscommand("CreateServer_GameMode","InstantAction");
}

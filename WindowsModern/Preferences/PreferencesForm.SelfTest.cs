using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace KeyKeyPreferences
{
    public sealed partial class PreferencesForm
    {
        // Programmatic UI hooks used by `--self-test` to verify Module Management & Generic tab end-to-end.
        public bool SetModuleEnabledForTest(string moduleId, bool enabled)
        {
            for (int i = 0; i < _moduleListIds.Count; ++i)
            {
                if (string.Equals(_moduleListIds[i], moduleId, StringComparison.Ordinal))
                {
                    _chkModules.SetItemChecked(i, enabled);
                    return _chkModules.GetItemChecked(i) == enabled;
                }
            }
            return false;
        }

        public bool IsModuleEnabledForTest(string moduleId)
        {
            for (int i = 0; i < _moduleListIds.Count; ++i)
            {
                if (string.Equals(_moduleListIds[i], moduleId, StringComparison.Ordinal))
                {
                    return _chkModules.GetItemChecked(i);
                }
            }
            return false;
        }

        public bool InstallCinAndRefreshForTest(string sourcePath)
        {
            CinTableInfo installed;
            string err;
            if (!CinHelper.InstallCinHeadless(_userDir, sourcePath, out installed, out err) || installed == null)
            {
                return false;
            }
            RefreshAfterCinInventoryChanged(installed.ModuleId, new[] { installed.ModuleId });
            return true;
        }

        public void SetCtrlBackslashToggleForTest(bool enabled)
        {
            _chkCtrlBackslash.Checked = enabled;
        }

        public bool SelectGenericModuleForTest(string moduleId)
        {
            for (int i = 0; i < _lstGenericModules.Items.Count; ++i)
            {
                var item = _lstGenericModules.Items[i] as ModuleListItem;
                if (item != null && string.Equals(item.Id, moduleId, StringComparison.Ordinal))
                {
                    _lstGenericModules.SelectedIndex = i;
                    return true;
                }
            }
            return false;
        }

        public void SetSelectedGenericOptionsForTest(
            int maxLen,
            bool commitAtMax,
            bool dynamicFreq,
            bool clearOnError,
            bool autoCompose,
            bool spaceFirst,
            string matchOne,
            string matchZeroOrMore)
        {
            _numGenMaxLen.Value = Math.Max(_numGenMaxLen.Minimum, Math.Min(_numGenMaxLen.Maximum, maxLen));
            _chkGenCommitAtMax.Checked = commitAtMax;
            _chkGenDynamicFreq.Checked = dynamicFreq;
            if (autoCompose)
            {
                _rbGenComposeLive.Checked = true;
            }
            else
            {
                _rbGenComposeManual.Checked = true;
                _chkGenClearOnError.Checked = clearOnError;
            }
            SelectComboByKey(_cmbGenSpaceMode, spaceFirst ? "SendCandidate" : "NextPage");
            _txtGenMatchOne.Text = matchOne ?? string.Empty;
            _txtGenMatchMore.Text = matchZeroOrMore ?? string.Empty;
            CommitActiveGenericControlsToDoc();
        }

        public void SetSelectedGenericCharSetForTest(string enc)
        {
            if (_cmbGenCharSet != null)
            {
                SelectCharacterSetCombo(_cmbGenCharSet, enc ?? string.Empty);
                CommitActiveGenericControlsToDoc();
            }
        }

        public string GetSelectedGenericCharSetForTest()
        {
            return _cmbGenCharSet != null ? EffectiveCharacterSetKey(_cmbGenCharSet) : string.Empty;
        }

        public void SetStroke5NumpadModeForTest(bool enabled)
        {
            if (_chkGenStroke5Numpad == null) return;
            _chkGenStroke5Numpad.Checked = enabled;
            CommitActiveGenericControlsToDoc();
        }

        public bool IsStroke5NumpadGroupVisibleForTest()
        {
            if (_grpGenStroke5Numpad == null) return false;
            return Visible ? _grpGenStroke5Numpad.Visible : (_stroke5NumpadVisible && _grpGenStroke5Numpad.Enabled);
        }

        public void SetShiftUppercaseForTest(bool enabled)
        {
            _chkShiftUppercase.Checked = enabled;
        }

        public void SetOneKeyTriggerForTest(string trigger)
        {
            SelectComboByKey(_cmbOneKeyTrigger, trigger ?? string.Empty);
        }

        public void SetRepeatCommitKeyForTest(string key)
        {
            SelectComboByKey(_cmbRepeatCommitKey, key ?? string.Empty);
        }

        public void SetChineseConverterToggleKeyForTest(string key)
        {
            SelectComboByKey(_cmbSimpToggleKey, string.IsNullOrEmpty(key) ? string.Empty : key.Trim().ToLowerInvariant());
        }

        public void SetUiLanguageForTest(string lang)
        {
            SelectComboByKey(_cmbUiLang, NormalizeUiLanguage(lang));
        }

        public int GetActivePageIndexForTest()
        {
            return _pages.IndexOf(_activePage);
        }

        public int SetPhraseFilterForTest(string filter)
        {
            if (_txtPhraseFilter == null) return -1;
            _txtPhraseFilter.Text = filter ?? string.Empty;
            RefreshPhraseGrid();
            return _phraseGrid != null ? _phraseGrid.Rows.Count : 0;
        }

        public bool TestAutoPhraseReadingAndAddForTest()
        {
            if (_txtNewPhrase == null || _txtNewReading == null || _phraseGrid == null) return false;
            SelectPage(_tabPhrases);
            SelectComboByKey(_cmbPhraseReadingMode, "Cantonese");
            _txtNewPhrase.Text = "\u5514\u8A72"; // 唔該
            string autoReading = (_txtNewReading.Text ?? string.Empty).Trim();
            if (File.Exists(_systemDbPath))
            {
                if (string.IsNullOrEmpty(autoReading) || autoReading.Contains("\u7CB5:"))
                {
                    return false;
                }
            }
            else
            {
                _txtNewReading.Text = "m goi";
            }
            AddUserPhrase();
            if (_phraseGrid.Rows.Count < 1) return false;
            if (_phraseGrid.RowTemplate != null && _phraseGrid.Rows[0].Height != _phraseGrid.RowTemplate.Height) return false;
            int filteredMatch = SetPhraseFilterForTest("\u5514\u8A72");
            int filteredMiss = SetPhraseFilterForTest("no_such_phrase_xyz");
            SetPhraseFilterForTest(string.Empty);
            bool storedAsCantonese = false;
            for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
            {
                if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u5514\u8A72", StringComparison.Ordinal))
                {
                    var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                    storedAsCantonese = (key != null && !string.IsNullOrEmpty(key.Reading) && key.Reading.StartsWith("\u7CB5:", StringComparison.Ordinal));
                    _phraseGrid.ClearSelection();
                    _phraseGrid.Rows[r].Selected = true;
                    DeleteSelectedPhrase();
                    break;
                }
            }
            return storedAsCantonese && filteredMatch == 1 && filteredMiss == 0;
        }

        public bool TestInlineEnterSafetyForTest()
        {
            if (!HandleInlineEnterOnControl(_txtPhraseFilter)) return false;
            _txtNewSnippetCategory.Text = "EnterSafeCat";
            if (!HandleInlineEnterOnControl(_txtNewSnippetCategory)) return false;
            _txtNewSnippetItem.Text = "EnterSafeItem";
            if (!HandleInlineEnterOnControl(_txtNewSnippetItem)) return false;
            RemoveSelectedSnippetCategory();
            ClearDirty();
            _userCannedDirty = false;
            return true;
        }

        public void SetPlayErrorSoundForTest(bool enabled)
        {
            _chkPlayErrorSound.Checked = enabled;
        }

        public void SetShowFloatingBarForTest(bool enabled)
        {
            _chkShowFloatingBar.Checked = enabled;
        }

        public bool TestCoreKeyKeyParityUiForTest()
        {
            // 1. Unified 3-option Chinese/EN toggle constraint + Issue #41 non-destructive InitialInputMode lock & hint
            string origAlpha = SelectedComboKey(_cmbAlphaToggleKey, "");
            bool origCommitRaw = _chkShiftCommitRawAscii != null && _chkShiftCommitRawAscii.Checked;
            string origInitMode = SelectedComboKey(_cmbInitialMode, "Chinese");
            SelectComboByKey(_cmbInitialMode, "English");
            SelectComboByKey(_cmbAlphaToggleKey, "CapsLock");
            if (IsShiftToggleCheckedForTest() || !IsCapsLockAlphaCheckedForTest()) return false;
            if (_chkShiftCommitRawAscii.Enabled) return false;
            if (_cmbInitialMode.Enabled || !IsInitialModeCapsHintVisibleForTest()) return false;
            if (SelectedComboKey(_cmbInitialMode, "Chinese") != "English") return false;
            SelectComboByKey(_cmbAlphaToggleKey, "Shift");
            if (IsCapsLockAlphaCheckedForTest() || !IsShiftToggleCheckedForTest()) return false;
            if (!_chkShiftCommitRawAscii.Enabled) return false;
            if (!_cmbInitialMode.Enabled || IsInitialModeCapsHintVisibleForTest()) return false;
            if (SelectedComboKey(_cmbInitialMode, "Chinese") != "English") return false;
            SelectComboByKey(_cmbAlphaToggleKey, "");
            if (_chkShiftCommitRawAscii.Enabled) return false;
            SelectComboByKey(_cmbInitialMode, origInitMode);
            SelectComboByKey(_cmbAlphaToggleKey, origAlpha);
            if (_chkShiftCommitRawAscii != null && _chkShiftCommitRawAscii.Enabled)
            {
                _chkShiftCommitRawAscii.Checked = origCommitRaw;
            }

            // 1b. Tab 0 English translation custom-table gating + inline hotkey collision notice
            bool origEn = _chkEnableEnglishTranslation.Checked;
            _chkEnableEnglishTranslation.Checked = false;
            bool enDisabledGatingOk = !_btnImportCustomEnglish.Enabled && !_btnClearCustomEnglish.Enabled;
            _chkEnableEnglishTranslation.Checked = true;
            bool enEnabledGatingOk = _btnImportCustomEnglish.Enabled;
            _chkEnableEnglishTranslation.Checked = origEn;
            if (!enDisabledGatingOk || !enEnabledGatingOk) return false;

            string origSimpKey = SelectedComboKey(_cmbSimpToggleKey, "");
            string origRepKey = SelectedComboKey(_cmbRepeatCommitKey, "");
            SelectComboByKey(_cmbSimpToggleKey, "k");
            SelectComboByKey(_cmbRepeatCommitKey, "k");
            bool collisionHandledOk = SelectedComboKey(_cmbSimpToggleKey, "BAD") == "" &&
                                      SelectedComboKey(_cmbRepeatCommitKey, "BAD") == "k" &&
                                      _hotkeyCollisionVisible &&
                                      !string.IsNullOrEmpty(_lblHotkeyCollisionNotice.Text);
            SelectComboByKey(_cmbSimpToggleKey, origSimpKey);
            SelectComboByKey(_cmbRepeatCommitKey, origRepKey);
            ShowHotkeyCollisionNotice(string.Empty, false);
            if (!collisionHandledOk) return false;

            // 2. Unified Tab 2 (Mixed & Tables): independent Cangjie/Quick Gen 3 vs Gen 5 editing,
            //    lossless hidden-key preservation, custom charset Tag preservation, and 2-way Compose radio constraint.
            SelectPage(_tabMixedAndTables);
            string origPunct5 = _genericDocs["Generic-cj5-hk-cin"].GetString("UseOverrideTable", "");
            string origSimPunct5 = _genericDocs["Generic-simplex5-hk-cin"].GetString("UseOverrideTable", "");
            string origCj5Enc = _genericDocs["Generic-cj5-hk-cin"].GetString("UseCharactersSupportedByEncoding", "BIG5-HKSCS");
            string origSim5Enc = _genericDocs["Generic-simplex5-hk-cin"].GetString("UseCharactersSupportedByEncoding", "BIG5-HKSCS");
            string origPunct3 = _genericDocs["Generic-cj-cin"].GetString("UseOverrideTable", "");
            string origSimPunct3 = _genericDocs["Generic-simplex-cin"].GetString("UseOverrideTable", "");
            string origCj3Enc = _genericDocs["Generic-cj-cin"].GetString("UseCharactersSupportedByEncoding", "BIG5-HKSCS");
            string origSim3Enc = _genericDocs["Generic-simplex-cin"].GetString("UseCharactersSupportedByEncoding", "BIG5-HKSCS");
            int origCj5MaxLen = _genericDocs["Generic-cj5-hk-cin"].GetInt("MaximumRadicalLength", 5);

            if (!SelectGenericModuleForTest("Generic-cj5-hk-cin")) return false;
            if (!_genCharSetVisible || _genMaxLenVisible || !_genWildcardCheckVisible || _genWildcardGroupVisible) return false;
            SelectComboByKey(_cmbGenPunctStyle, "Punctuations-cj-mixedwidth-cin");
            SetSelectedGenericCharSetForTest("");
            // Test 2-way Compose Mode radio mutual exclusion: switching to Live disables ClearOnError and persists false
            bool origCj5Live = _rbGenComposeLive.Checked;
            bool origCj5Clear = _chkGenClearOnError.Checked;
            _rbGenComposeLive.Checked = true;
            bool liveDisablesClearOk = !_chkGenClearOnError.Enabled &&
                                       _genericDocs["Generic-cj5-hk-cin"].GetBool("ComposeWhileTyping", false) &&
                                       !_genericDocs["Generic-cj5-hk-cin"].GetBool("ClearReadingBufferAtCompositionError", true);
            _rbGenComposeManual.Checked = true;
            _chkGenClearOnError.Checked = origCj5Clear;
            if (origCj5Live) _rbGenComposeLive.Checked = true;
            if (!liveDisablesClearOk) return false;

            if (!SelectGenericModuleForTest("Generic-simplex5-hk-cin")) return false;
            if (!_genCharSetVisible || _genMaxLenVisible || _genCommitAtMaxVisible || _genWildcardCheckVisible) return false;
            SelectComboByKey(_cmbGenPunctStyle, "Punctuations-cj-halfwidth-cin");
            SetSelectedGenericCharSetForTest("BIG-5");
            bool gen5Isolated =
                _genericDocs["Generic-cj5-hk-cin"].GetString("UseOverrideTable", "") == "Punctuations-cj-mixedwidth-cin" &&
                _genericDocs["Generic-cj-cin"].GetString("UseOverrideTable", "") == origPunct3 &&
                _genericDocs["Generic-simplex5-hk-cin"].GetString("UseOverrideTable", "") == "Punctuations-cj-halfwidth-cin" &&
                _genericDocs["Generic-simplex-cin"].GetString("UseOverrideTable", "") == origSimPunct3 &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == "" &&
                _genericDocs["Generic-simplex5-hk-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == "BIG-5" &&
                _genericDocs["Generic-cj-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == origCj3Enc &&
                _genericDocs["Generic-simplex-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == origSim3Enc &&
                _genericDocs["Generic-cj5-hk-cin"].GetInt("MaximumRadicalLength", -1) == origCj5MaxLen;

            // Verify partial/custom Cangjie wildcard pairs survive unrelated Cangjie edits until explicitly toggled.
            string origCj5One = _genericDocs["Generic-cj5-hk-cin"].GetString("MatchOneChar", "?");
            string origCj5More = _genericDocs["Generic-cj5-hk-cin"].GetString("MatchZeroOrMoreChar", "*");
            _genericDocs["Generic-cj5-hk-cin"].SetString("MatchOneChar", "!");
            _genericDocs["Generic-cj5-hk-cin"].SetString("MatchZeroOrMoreChar", string.Empty);
            SelectGenericModuleForTest("Generic-cj5-hk-cin");
            bool origCj5ShiftUpper = _chkGenShiftUppercase.Checked;
            _chkGenShiftUppercase.Checked = !origCj5ShiftUpper;
            bool partialWildcardPreserved =
                _chkGenWildcard.Checked &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("MatchOneChar", "BAD") == "!" &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("MatchZeroOrMoreChar", "BAD") == string.Empty;
            _chkGenShiftUppercase.Checked = origCj5ShiftUpper;
            _chkGenWildcard.Checked = false;
            bool wildcardClearedOnExplicitUncheck =
                _genericDocs["Generic-cj5-hk-cin"].GetString("MatchOneChar", "BAD") == string.Empty &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("MatchZeroOrMoreChar", "BAD") == string.Empty;
            _chkGenWildcard.Checked = true;
            bool wildcardRestoredOnExplicitCheck =
                _genericDocs["Generic-cj5-hk-cin"].GetString("MatchOneChar", "BAD") == "?" &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("MatchZeroOrMoreChar", "BAD") == "*";
            _genericDocs["Generic-cj5-hk-cin"].SetString("MatchOneChar", origCj5One);
            _genericDocs["Generic-cj5-hk-cin"].SetString("MatchZeroOrMoreChar", origCj5More);
            LoadSelectedGenericPane();
            if (!partialWildcardPreserved || !wildcardClearedOnExplicitUncheck || !wildcardRestoredOnExplicitCheck)
            {
                return false;
            }

            // Verify custom non-preset UseCharactersSupportedByEncoding preservation via Tag without mutating Items
            SelectGenericModuleForTest("Generic-cj5-hk-cin");
            SelectCharacterSetCombo(_cmbGenCharSet, "CUSTOM-ENC");
            bool customEncPreserved =
                _cmbGenCharSet.SelectedIndex == -1 &&
                string.Equals(EffectiveCharacterSetKey(_cmbGenCharSet), "CUSTOM-ENC", StringComparison.Ordinal);
            SelectComboByKey(_cmbGenPunctStyle, origPunct5);
            SetSelectedGenericCharSetForTest(origCj5Enc);
            SelectGenericModuleForTest("Generic-simplex5-hk-cin");
            SelectComboByKey(_cmbGenPunctStyle, origSimPunct5);
            SetSelectedGenericCharSetForTest(origSim5Enc);
            if (!gen5Isolated || !customEncPreserved) return false;

            if (!SelectGenericModuleForTest("Generic-simplex-cin")) return false;
            if (_chkGenDynamicFreq.Checked) return false; // Classic Quick 3 defaults to fixed order
            SelectComboByKey(_cmbGenPunctStyle, "Punctuations-cj-mixedwidth-cin");
            if (!SelectGenericModuleForTest("Generic-cj-cin")) return false;
            SelectComboByKey(_cmbGenPunctStyle, "Punctuations-cj-halfwidth-cin");
            SetSelectedGenericCharSetForTest("");
            bool gen3UpdatedOnlyGen3 =
                _genericDocs["Generic-cj-cin"].GetString("UseOverrideTable", "") == "Punctuations-cj-halfwidth-cin" &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("UseOverrideTable", "") == origPunct5 &&
                _genericDocs["Generic-simplex-cin"].GetString("UseOverrideTable", "") == "Punctuations-cj-mixedwidth-cin" &&
                _genericDocs["Generic-simplex5-hk-cin"].GetString("UseOverrideTable", "") == origSimPunct5 &&
                _genericDocs["Generic-cj-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == "" &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == origCj5Enc;
            SelectComboByKey(_cmbGenPunctStyle, origPunct3);
            SetSelectedGenericCharSetForTest(origCj3Enc);
            SelectGenericModuleForTest("Generic-simplex-cin");
            SelectComboByKey(_cmbGenPunctStyle, origSimPunct3);
            if (!gen3UpdatedOnlyGen3) return false;

            // 2b. Cantonese punctuation style & dynamic numeric-tone hint
            SelectPage(_tabCantonese);
            string origCantoPunct = SelectedComboKey(_cmbCantoPunctStyle, "");
            SelectComboByKey(_cmbCantoPunctStyle, "Punctuations-cj-halfwidth-cin");
            bool cantoPunctOk = SelectedComboKey(_cmbCantoPunctStyle, "") == "Punctuations-cj-halfwidth-cin";
            SelectComboByKey(_cmbCantoPunctStyle, origCantoPunct);
            bool origCantoTones = _chkCantoNumericTones.Checked;
            _chkCantoNumericTones.Checked = true;
            bool cantoToneHintOk = _cantoToneHintVisible && !string.IsNullOrEmpty(_lblCantoToneHint.Text);
            _chkCantoNumericTones.Checked = origCantoTones;
            if (!cantoPunctOk || !cantoToneHintOk) return false;

            // 3. Tab 3 (Pinyin / Phonetic): segmented view switching (zero dirty), independent TraditionalMandarin layout + selKeys, BopomofoCorrection
            SelectPage(_tabPhonetic);
            bool prevDirtyBeforeSwitch = _isDirty;
            ClearDirty();
            SelectPhoneticSubView("SmartBpmf");
            SelectPhoneticSubView("TradBpmf");
            SelectPhoneticSubView("Pinyin");
            if (IsApplyEnabledForTest()) return false;
            if (prevDirtyBeforeSwitch) MarkDirty();
            SelectPhoneticSubView("SmartBpmf");
            SelectComboByKey(_cmbBpmfLayout, "ETen");
            _chkBopomofoCorrection.Checked = true;
            SelectPhoneticSubView("TradBpmf");
            SelectComboByKey(_cmbTradBpmfLayout, "Hsu");
            int tradAsdfIdx = _cmbTradSelKeys.Items.IndexOf("asdfghjkl");
            if (tradAsdfIdx >= 0) _cmbTradSelKeys.SelectedIndex = tradAsdfIdx;
            _chkTradAllowNonBig5.Checked = false;
            SelectPhoneticSubView("Pinyin");

            // 4. Tab 6 (Appearance): floating-bar -> transparent-bar non-destructive constraint + 2-widget color picker (11 presets, zero __custom__)
            SelectPage(_tabAppearance);
            bool origFloatBar = _chkShowFloatingBar.Checked;
            _chkShowFloatingBar.Checked = true;
            _chkTransparentBar.Checked = true;
            _chkShowFloatingBar.Checked = false;
            bool floatBarConstraintOk = !_chkTransparentBar.Enabled && _chkTransparentBar.Checked;
            _chkShowFloatingBar.Checked = origFloatBar;
            if (!floatBarConstraintOk) return false;

            _chkFloatingInputBuffer.Checked = true;
            _chkKeyboardFollowCursor.Checked = false;
            if (_cmbHighlightColor.Items.Count != 11 || _cmbCandBgColor.Items.Count != 11 || _cmbCandTextColor.Items.Count != 11)
            {
                return false;
            }
            // Verify custom #RRGGBB, #RGB, and legacy Yahoo! KeyKey "Color <argb>" / "Color <r> <g> <b>" handling without popping ColorDialog
            SelectCandidateColorCombo(_cmbHighlightColor, _swatchHighlightColor, "#10B981", v => _prevHighlightColorKey = v);
            SelectCandidateColorCombo(_cmbCandBgColor, _swatchCandBgColor, "Color -16711936", v => _prevCandBgColorKey = v);
            SelectCandidateColorCombo(_cmbCandTextColor, _swatchCandTextColor, "#f80", v => _prevCandTextColorKey = v);
            Color parsedTriplet;
            bool customColorOk =
                EffectiveCandidateColorKey(_cmbHighlightColor) == "#10B981" &&
                _cmbHighlightColor.SelectedIndex == -1 &&
                EffectiveCandidateColorKey(_cmbCandBgColor) == "#00FF00" &&
                _cmbCandBgColor.SelectedIndex == -1 &&
                EffectiveCandidateColorKey(_cmbCandTextColor) == "#FF8800" &&
                _cmbCandTextColor.SelectedIndex == -1 &&
                TryParseCandidateColorValue("Color 16 185 129", out parsedTriplet) &&
                parsedTriplet.R == 16 && parsedTriplet.G == 185 && parsedTriplet.B == 129;
            if (!customColorOk) return false;
            // Seed legacy BackgroundColor/TextColor keys so SaveSettings() proves they are retired cleanly on save.
            _generalDoc.SetString("BackgroundColor", "#111827");
            _generalDoc.SetString("TextColor", "#F9FAFB");
            SelectCandidateColorCombo(_cmbHighlightColor, _swatchHighlightColor, "Blue", v => _prevHighlightColorKey = v);
            SelectCandidateColorCombo(_cmbCandBgColor, _swatchCandBgColor, "Black", v => _prevCandBgColorKey = v);
            SelectCandidateColorCombo(_cmbCandTextColor, _swatchCandTextColor, "White", v => _prevCandTextColorKey = v);

            // Verify ColorSwatchButton claims Enter before Form.AcceptButton (_btnOk) while preserving Space, Escape, and Tab.
            if (_swatchHighlightColor == null ||
                !_swatchHighlightColor.AcceptsInputKeyForTest(Keys.Enter) ||
                _swatchHighlightColor.AcceptsInputKeyForTest(Keys.Escape) ||
                _swatchHighlightColor.AcceptsInputKeyForTest(Keys.Tab) ||
                _swatchHighlightColor.AcceptsInputKeyForTest(Keys.Control | Keys.Enter))
            {
                return false;
            }
            int swatchClicks = 0;
            EventHandler swatchClickProbe = (s, e) => { ++swatchClicks; };
            bool prevSupColor = _suppressColorDialog;
            _suppressColorDialog = true;
            _swatchHighlightColor.Click += swatchClickProbe;
            try
            {
                IntPtr unusedFormHandle = Handle;
                IntPtr swatchHandle = _swatchHighlightColor.Handle;
                if (unusedFormHandle == IntPtr.Zero || swatchHandle == IntPtr.Zero) return false;
                var enterMsg = new Message { HWnd = swatchHandle, Msg = 0x0100, WParam = (IntPtr)(int)Keys.Enter, LParam = IntPtr.Zero };
                if (_swatchHighlightColor.PreProcessMessage(ref enterMsg)) return false;
                Program.SendKeyDownForTest(swatchHandle, Keys.Enter);
                Program.SendKeyDownForTest(swatchHandle, Keys.Space);
                if (swatchClicks != 2 || IsDisposed) return false;
            }
            finally
            {
                _swatchHighlightColor.Click -= swatchClickProbe;
                _suppressColorDialog = prevSupColor;
            }

            // 5. EditPhraseDialog creation & polyphone ComboBox population (including active scheme in prompt)
            using (Form editDlg = CreateEditPhraseDialog(new PhraseRowKey("\u597D\u884C", "\u7CB5:hou,haang")))
            {
                if (editDlg == null) return false;
            }

            // 6. Unsaved-changes close prompt predicate must stay false during headless tests / clean state
            if (ShouldPromptUnsavedChangesOnClose(CloseReason.UserClosing) ||
                ShouldPromptUnsavedChangesOnClose(CloseReason.ApplicationExitCall))
            {
                return false;
            }

            return true;
        }

        public bool TestRestoreDefaultsInMemoryForTest()
        {
            string origLang = SelectedComboKey(_cmbUiLang, _lang);
            SelectComboByKey(_cmbOneKeyTrigger, "~");
            SelectComboByKey(_cmbAlphaToggleKey, "CapsLock");
            SelectComboByKey(_cmbCantoScheme, "Jyutping");
            _chkCantoFuzzy.Checked = false;
            _chkPlayErrorSound.Checked = false;
            // Also mutate an active .cin table on Tab 2 before Restore Defaults so PopulateControls()
            // proves OnGenericOptionChanged does not overwrite restored defaults with stale control state.
            SelectPage(_tabMixedAndTables);
            SelectGenericModuleForTest("Generic-cj-cin");
            SetSelectedGenericCharSetForTest(string.Empty);
            _rbGenComposeLive.Checked = true;
            _chkGenWildcard.Checked = false;
            ResetSettingsToDefaultsInMemory();

            bool ok =
                IsApplyEnabledForTest() &&
                SelectedComboKey(_cmbUiLang, "") == origLang &&
                SelectedComboKey(_cmbOneKeyTrigger, "BAD") == "" &&
                SelectedComboKey(_cmbAlphaToggleKey, "BAD") == "" &&
                SelectedComboKey(_cmbCantoScheme, "") == "NewYale" &&
                _chkCantoFuzzy.Checked &&
                _chkCantoInitialAbbrev.Checked &&
                _chkCantoMixedAbbrev.Checked &&
                _chkPlayErrorSound.Checked &&
                IsModuleEnabledForTest("SmartCantonese") &&
                IsModuleEnabledForTest("BlendedMixed") &&
                !IsModuleEnabledForTest("Generic-NewYale-cin") &&
                _genericDocs["Generic-cj-cin"].GetString("UseCharactersSupportedByEncoding", "") == "BIG5-HKSCS" &&
                !_genericDocs["Generic-cj-cin"].GetBool("ComposeWhileTyping", true) &&
                _genericDocs["Generic-cj-cin"].GetString("MatchOneChar", "") == "?" &&
                _genericDocs["Generic-cj-cin"].GetString("MatchZeroOrMoreChar", "") == "*" &&
                _genericDocs["Generic-NewYale-cin"].GetBool("ComposeWhileTyping", false);

            // Reload from disk without saving to prove ResetSettingsToDefaultsInMemory is reversible via Cancel.
            LoadAllDocs();
            PopulateControls();
            ClearDirty();
            return ok;
        }

        public void DumpUiAuditPngsForTest(string outDir, string prefix = null)
        {
            Directory.CreateDirectory(outDir);
            string pfx = !string.IsNullOrEmpty(prefix)
                ? prefix
                : (string.Equals(_lang, "en", StringComparison.OrdinalIgnoreCase) ? "prefs_en_150_" : "prefs_150_");
            string[] names = new[]
            {
                pfx + "tab0_general.png",
                pfx + "tab1_cantonese.png",
                pfx + "tab2_mixed_tables.png",
                pfx + "tab3_phonetic.png",
                pfx + "tab4_phrases.png",
                pfx + "tab5_snippets.png",
                pfx + "tab6_appearance.png",
                pfx + "tab7_about.png"
            };
            Action<string> captureCurrent = (fileName) =>
            {
                PerformLayout();
                Application.DoEvents();
                using (var bmp = new Bitmap(Width, Height))
                {
                    DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                    bmp.Save(Path.Combine(outDir, fileName), System.Drawing.Imaging.ImageFormat.Png);
                }
            };
            try
            {
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                for (int i = 0; i < _pages.Count && i < names.Length; ++i)
                {
                    SelectPageByIndexForTest(i);
                    captureCurrent(names[i]);
                }

                // Contextual sub-views on Tab 2 (Cangjie 5 HK + 5-Stroke), Tab 3 (Smart/Trad Bopomofo), and Footer Sandbox open
                SelectPage(_tabMixedAndTables);
                if (SelectGenericModuleForTest("Generic-cj5-hk-cin")) captureCurrent(pfx + "tab2_mixed_cangjie5.png");
                if (SelectGenericModuleForTest("Generic-stroke5-cin")) captureCurrent(pfx + "tab2_mixed_stroke5.png");
                SelectGenericModuleForTest("BlendedMixed");

                SelectPage(_tabPhonetic);
                SelectPhoneticSubView("SmartBpmf");
                captureCurrent(pfx + "tab3_phonetic_smart_bpmf.png");
                SelectPhoneticSubView("TradBpmf");
                captureCurrent(pfx + "tab3_phonetic_trad_bpmf.png");
                SelectPhoneticSubView("Pinyin");

                SelectPage(_tabCantonese);
                ToggleSandboxDrawer(true);
                captureCurrent(pfx + "tab1_cantonese_sandbox_open.png");
                ToggleSandboxDrawer(false);

                // Tab 7 in Update Available state
                SelectPage(_tabAbout);
                SetSimulatedUpdateAvailableForTest("1.2.1", "https://github.com/keithligh/KeyKeyWin/releases/tag/v1.2.1");
                captureCurrent(pfx + "tab7_about_update_available.png");
                ResetUpdateUiForTest();

                using (Form editDlg = CreateEditPhraseDialog(new PhraseRowKey("\u771F\u4FC2", "\u7CB5:zan,hai")))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(editDlg);
                        editDlg.PerformLayout();
                        Application.DoEvents();
                        using (var bmp = new Bitmap(editDlg.Width, editDlg.Height))
                        {
                            editDlg.DrawToBitmap(bmp, new Rectangle(0, 0, editDlg.Width, editDlg.Height));
                            bmp.Save(Path.Combine(outDir, pfx + "edit_phrase_dialog.png"), System.Drawing.Imaging.ImageFormat.Png);
                        }
                    }
                    finally
                    {
                        editDlg.Hide();
                    }
                }
                WinFormsDpiHelper.DpiFontBag unusedExclFonts;
                using (Form exclDlg = CreateExcludedPhrasesDialog(out unusedExclFonts))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(exclDlg);
                        exclDlg.PerformLayout();
                        Application.DoEvents();
                        using (var bmp = new Bitmap(exclDlg.Width, exclDlg.Height))
                        {
                            exclDlg.DrawToBitmap(bmp, new Rectangle(0, 0, exclDlg.Width, exclDlg.Height));
                            bmp.Save(Path.Combine(outDir, pfx + "excluded_phrases_dialog.png"), System.Drawing.Imaging.ImageFormat.Png);
                        }
                    }
                    finally
                    {
                        exclDlg.Hide();
                    }
                }
            }
            finally
            {
                Hide();
            }
        }

        public void DumpLiveRescaledCrit02PngsForTest(string outDir, string tag)
        {
            Directory.CreateDirectory(outDir);
            try
            {
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);

                // Capture ExcludedPhrasesDialog after genuine live 1.0x -> 1.5x DPI rescale (CRIT-02 surface #2)
                WinFormsDpiHelper.DpiFontBag exclFonts;
                using (Form exclDlg = CreateExcludedPhrasesDialog(out exclFonts))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(exclDlg);
                        float exclScale = 1.0f;
                        WinFormsDpiHelper.RescaleFormForTest(exclDlg, 1.0f, 1.5f, ref exclScale, exclFonts, 460, 320, null);
                        exclDlg.PerformLayout();
                        Application.DoEvents();
                        using (var bmp = new Bitmap(Math.Max(1, exclDlg.Width), Math.Max(1, exclDlg.Height)))
                        {
                            exclDlg.DrawToBitmap(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height));
                            bmp.Save(Path.Combine(outDir, "prefs_" + tag + "_rescaled_100_to_150_excluded_phrases.png"), System.Drawing.Imaging.ImageFormat.Png);
                        }
                    }
                    finally
                    {
                        exclDlg.Hide();
                    }
                }

                // Capture Tab 4 (_phraseGrid) after genuine live 1.0x -> 1.5x DPI rescale (CRIT-02 surface #1)
                WinFormsDpiHelper.RescaleFormForTest(this, 1.0f, 1.5f, ref _dpiScale, _fonts, 840, 620, () =>
                {
                    RefreshDpiBitmaps();
                    FitAllComboBoxes();
                    FitModuleListExactRows();
                    if (_previewPanel != null) _previewPanel.Invalidate();
                });
                SelectPageByIndexForTest(4);
                PerformLayout();
                Application.DoEvents();
                using (var bmp = new Bitmap(Math.Max(1, Width), Math.Max(1, Height)))
                {
                    DrawToBitmap(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height));
                    bmp.Save(Path.Combine(outDir, "prefs_" + tag + "_rescaled_100_to_150_tab4_phrases.png"), System.Drawing.Imaging.ImageFormat.Png);
                }
            }
            finally
            {
                Hide();
            }
        }

        public void SetCantoneseAdvancedForTest(bool dynamicFreq, bool numericTones)
        {
            _chkCantoDynamicFreq.Checked = dynamicFreq;
            _chkCantoNumericTones.Checked = numericTones;
        }

        public void SetPerImSpaceModesForTest(bool cantoSendFirst, bool blendedSendFirst, bool pinyinSendFirst)
        {
            SelectComboByKey(_cmbCantoSpaceMode, cantoSendFirst ? "SendCandidate" : "NextPage");
            SelectComboByKey(_cmbBlendedSpaceMode, blendedSendFirst ? "SendCandidate" : "NextPage");
            SelectComboByKey(_cmbPinyinSpaceMode, pinyinSendFirst ? "SendCandidate" : "NextPage");
        }

        public bool MatchesPerImSpaceModesForTest(bool cantoSendFirst, bool blendedSendFirst, bool pinyinSendFirst)
        {
            return string.Equals(SelectedComboKey(_cmbCantoSpaceMode, ""), cantoSendFirst ? "SendCandidate" : "NextPage", StringComparison.Ordinal) &&
                   string.Equals(SelectedComboKey(_cmbBlendedSpaceMode, ""), blendedSendFirst ? "SendCandidate" : "NextPage", StringComparison.Ordinal) &&
                   string.Equals(SelectedComboKey(_cmbPinyinSpaceMode, ""), pinyinSendFirst ? "SendCandidate" : "NextPage", StringComparison.Ordinal);
        }

        public bool SelectPageByIndexForTest(int index)
        {
            if (index < 0 || index >= _pages.Count) return false;
            SelectPage(_pages[index]);
            return _activePage == _pages[index];
        }

        public bool IsApplyEnabledForTest()
        {
            return _isDirty && _btnApply != null && _btnApply.Enabled;
        }

        public void SetCantoneseOptionsForTest(string scheme, bool fuzzy, bool abbrev = false, bool mixedAbbrev = false)
        {
            SelectComboByKey(_cmbCantoScheme, string.IsNullOrEmpty(scheme) ? "NewYale" : scheme);
            _chkCantoFuzzy.Checked = fuzzy;
            _chkCantoInitialAbbrev.Checked = abbrev;
            _chkCantoMixedAbbrev.Checked = mixedAbbrev;
        }

        public void SetHanyuPinyinOptionsForTest(string selKeys, string punctStyle, bool numericTones, bool dynamicFreq, bool escClears, bool shiftUpper)
        {
            if (!string.IsNullOrEmpty(selKeys))
            {
                int idx = _cmbPinyinSelKeys.Items.IndexOf(selKeys);
                if (idx >= 0) _cmbPinyinSelKeys.SelectedIndex = idx;
            }
            SelectPunctuationStyleCombo(_cmbPinyinPunctStyle, punctStyle ?? string.Empty);
            _chkPinyinNumericTones.Checked = numericTones;
            _chkPinyinDynamicFreq.Checked = dynamicFreq;
            _chkPinyinEscClears.Checked = escClears;
            _chkPinyinShiftUppercase.Checked = shiftUpper;
        }

        public void SetReverseLookupForTest(string reverseLookupId)
        {
            SelectComboByKey(_cmbReverseLookup, reverseLookupId ?? string.Empty);
        }

        public bool IsPhraseGridLoadedForTest()
        {
            return _phraseGridLoaded;
        }

        public bool AreBuiltInSnippetsLoadedForTest()
        {
            return _builtInSnippetsLoaded;
        }

        public void AddUserCannedSnippetForTest(string categoryName, bool isButtonList, string snippetText)
        {
            EnsureBuiltInSnippetsLoaded();
            CannedCategoryEntry cat = null;
            for (int i = 0; i < _userCannedCategories.Count; ++i)
            {
                if (string.Equals(_userCannedCategories[i].Name, categoryName, StringComparison.Ordinal))
                {
                    cat = _userCannedCategories[i];
                    break;
                }
            }
            if (cat == null)
            {
                cat = new CannedCategoryEntry(categoryName, isButtonList);
                _userCannedCategories.Add(cat);
            }
            cat.IsButtonList = isButtonList;
            if (!string.IsNullOrEmpty(snippetText))
                cat.Items.Add(snippetText);
            _userCannedDirty = true;
            MarkDirty();
            PopulateSnippetsList(categoryName);
        }

        public bool TestToolbarArrowNavigationForTest()
        {
            if (_toolbarButtons.Count < 2) return false;
            IntPtr formHandle = Handle;
            if (formHandle == IntPtr.Zero) return false;
            for (int i = 0; i < _toolbarButtons.Count; ++i)
            {
                if (_toolbarButtons[i].Handle == IntPtr.Zero) return false;
            }
            ToolbarTabButton first = _toolbarButtons[0];
            if (!first.AcceptsInputKeyForTest(Keys.Right) ||
                !first.AcceptsInputKeyForTest(Keys.Left) ||
                first.AcceptsInputKeyForTest(Keys.Tab))
            {
                return false;
            }
            SelectPage(_pages[0]);
            Program.SendKeyDownForTest(first.Handle, Keys.Right);
            if (_activePage != _pages[1])
            {
                return false;
            }
            Program.SendKeyDownForTest(_toolbarButtons[1].Handle, Keys.Left);
            return _activePage == _pages[0];
        }

        public bool TestSnippetDirtyStateForTest()
        {
            ClearDirty();
            if (IsApplyEnabledForTest()) return false;

            // Unsuccessful/no-op snippet add must NOT mark the form dirty.
            _txtNewSnippetItem.Text = "   ";
            AddSnippetItem();
            if (IsApplyEnabledForTest()) return false;

            // Add category -> dirty
            _txtNewSnippetCategory.Text = "SelfTestCat";
            AddSnippetCategory();
            if (!IsApplyEnabledForTest()) return false;

            // Add two items -> dirty
            ClearDirty();
            _txtNewSnippetItem.Text = "Alpha";
            AddSnippetItem();
            if (!IsApplyEnabledForTest()) return false;

            ClearDirty();
            _txtNewSnippetItem.Text = "Beta";
            AddSnippetItem();
            if (!IsApplyEnabledForTest()) return false;

            // Out-of-bounds move (index 0 up) -> no-op must NOT mark dirty
            ClearDirty();
            _lstSnippetItems.SelectedIndex = 0;
            MoveSelectedSnippetItem(-1);
            if (IsApplyEnabledForTest()) return false;

            // Valid reorder (index 1 up) -> dirty
            _lstSnippetItems.SelectedIndex = 1;
            MoveSelectedSnippetItem(-1);
            if (!IsApplyEnabledForTest()) return false;

            // Delete item -> dirty
            ClearDirty();
            _lstSnippetItems.SelectedIndex = 0;
            RemoveSelectedSnippetItem();
            if (!IsApplyEnabledForTest()) return false;

            // Remove category -> dirty
            ClearDirty();
            RemoveSelectedSnippetCategory();
            if (!IsApplyEnabledForTest()) return false;

            ClearDirty();
            _userCannedDirty = false;
            return true;
        }

        public bool TestSandboxAndPreviewForTest()
        {
            if (_txtLiveSandbox == null || !_txtLiveSandbox.Multiline || !_txtLiveSandbox.AcceptsReturn)
            {
                return false;
            }
            if (_previewPanel == null)
            {
                return false;
            }
            string origTheme = SelectedComboKey(_cmbTheme, "Auto");
            string origOrient = SelectedComboKey(_cmbCandOrientation, "vertical");
            decimal origFont = _numFontSize.Value;
            bool wasDirty = _isDirty;
            _suppressDirty = true;
            try
            {
                string[] themes = new[] { "Auto", "Dark", "Light", "Classic" };
                bool[] orientations = new[] { false, true };
                foreach (string t in themes)
                {
                    SelectComboByKey(_cmbTheme, t);
                    foreach (bool h in orientations)
                    {
                        SelectComboByKey(_cmbCandOrientation, h ? "horizontal" : "vertical");
                        _numFontSize.Value = 24;
                        using (var bmp = new Bitmap(420, 180))
                        {
                            _previewPanel.Size = new Size(420, 180);
                            _previewPanel.DrawToBitmap(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height));
                        }
                    }
                }
                SelectComboByKey(_cmbTheme, origTheme);
                SelectComboByKey(_cmbCandOrientation, origOrient);
                _numFontSize.Value = origFont;
            }
            finally
            {
                _suppressDirty = false;
                if (!wasDirty) ClearDirty();
            }
            return true;
        }

        public string GetAssociatedPhraseModeForTest()
        {
            return PlistStore.NormalizeAssociatedPhraseMode(SelectedComboKey(_cmbAssociatedPhraseMode, "Cantonese"));
        }

        public void SetAssociatedPhraseEnabledForTest(bool enabled)
        {
            if (_chkAssociatedPhrase != null)
            {
                _chkAssociatedPhrase.Checked = enabled;
            }
        }

        public void SetAssociatedPhraseModeForTest(string modeKey)
        {
            if (_cmbAssociatedPhraseMode != null)
            {
                SelectComboByKey(_cmbAssociatedPhraseMode, PlistStore.NormalizeAssociatedPhraseMode(modeKey));
            }
        }

        public bool TryStageCustomAssociatedPhrasesFileForTest(string sourcePath, out string error)
        {
            return TryStageCustomAssociatedPhrasesFromFile(sourcePath, out error);
        }

        public bool IsClearCustomAssociatedPhrasesEnabledForTest()
        {
            return _btnClearCustomAssoc != null && _btnClearCustomAssoc.Enabled;
        }

        public void ClearCustomAssociatedPhrasesForTest()
        {
            ClearCustomAssociatedPhrasesInteractive();
        }

        public int GetCustomAssociatedPhraseHeadCountForTest()
        {
            return _pendingCustomAssocHeadCount;
        }

        public void SetEnableEnglishTranslationForTest(bool enabled)
        {
            if (_chkEnableEnglishTranslation != null)
            {
                _chkEnableEnglishTranslation.Checked = enabled;
            }
        }

        public bool IsEnableEnglishTranslationCheckedForTest()
        {
            return _chkEnableEnglishTranslation != null && _chkEnableEnglishTranslation.Checked;
        }

        public void SetBlendedMixedCangjieGenerationForTest(string gen)
        {
            if (_cmbBlendedCjGen != null)
            {
                SelectComboByKey(_cmbBlendedCjGen, gen);
            }
        }

        public bool TryStageCustomEnglishTranslationFileForTest(string sourcePath, out string error)
        {
            return TryStageCustomEnglishTranslationFromFile(sourcePath, out error);
        }

        public void ClearCustomEnglishTranslationForTest()
        {
            ClearCustomEnglishTranslationInteractive();
        }

        public int GetCustomEnglishTranslationWordCountForTest()
        {
            return _pendingCustomEnglishWordCount;
        }

        public bool TestKeyKeySoulAndHkFidelityUiForTest()
        {
            // 1. Verify Don Norman 8-tab HK-first toolbar order & icon ID mapping (retired icon 4)
            if (_pages.Count != 8 || _pages[0] != _tabGeneral || _pages[1] != _tabCantonese ||
                _pages[2] != _tabMixedAndTables || _pages[3] != _tabPhonetic || _pages[4] != _tabPhrases ||
                _pages[5] != _tabSnippets || _pages[6] != _tabAppearance || _pages[7] != _tabAbout)
            {
                return false;
            }
            int[] expectedIconIds = new[] { 0, 1, 3, 2, 5, 6, 7, 8 };
            if (_toolbarIconIds.Count != expectedIconIds.Length) return false;
            for (int i = 0; i < expectedIconIds.Length; ++i)
            {
                if (_toolbarIconIds[i] != expectedIconIds[i]) return false;
            }

            // 2. Verify HK-first Module Management order (including RelaxHK, NewYale, Quick 3 & Cangjie 3) & exact whole-row height
            int modItemH = Math.Max(1, _chkModules.ItemHeight);
            if (_chkModules.IntegralHeight ||
                _chkModules.Height < modItemH * 5 ||
                _moduleListIds.Count < CinHelper.BuiltInOrderedModuleIds.Length)
            {
                return false;
            }
            for (int mi = 0; mi < CinHelper.BuiltInOrderedModuleIds.Length; ++mi)
            {
                if (!string.Equals(_moduleListIds[mi], CinHelper.BuiltInOrderedModuleIds[mi], StringComparison.Ordinal))
                {
                    return false;
                }
            }
            string mixModLabel = _chkModules.Items.Count > 1 && _chkModules.Items[1] != null ? _chkModules.Items[1].ToString() : string.Empty;
            if (mixModLabel.IndexOf("混合輸入", StringComparison.Ordinal) < 0 &&
                mixModLabel.IndexOf("混合输入", StringComparison.Ordinal) < 0 &&
                mixModLabel.IndexOf("Mixed", StringComparison.Ordinal) < 0)
            {
                return false;
            }

            string nyModLabel = _chkModules.Items.Count > 2 && _chkModules.Items[2] != null ? _chkModules.Items[2].ToString() : string.Empty;
            string expectedNyTag = T("單字碼表", "单字码表", "Single-Char Table");
            if (nyModLabel.IndexOf(expectedNyTag, StringComparison.Ordinal) < 0)
            {
                return false;
            }

            string rhkModLabel = _chkModules.Items.Count > 3 && _chkModules.Items[3] != null ? _chkModules.Items[3].ToString() : string.Empty;
            if ((rhkModLabel.IndexOf("鬆馳耶魯", StringComparison.Ordinal) < 0 &&
                 rhkModLabel.IndexOf("松驰耶鲁", StringComparison.Ordinal) < 0 &&
                 rhkModLabel.IndexOf("RelaxHK", StringComparison.Ordinal) < 0) ||
                rhkModLabel.IndexOf("鬆馳粵拼", StringComparison.Ordinal) >= 0 ||
                rhkModLabel.IndexOf("松驰粤拼", StringComparison.Ordinal) >= 0)
            {
                return false;
            }

            // 2b. Verify Generic-NewYale-cin absent-key suppression, upgrade safety, and explicit empty []
            PlistDocument savedGenDoc = _generalDoc;
            string savedPrimaryIm = SelectedComboKey(_cmbPrimaryIm, PlistStore.DefaultPrimaryInputMethod);
            bool prevSupDirty = _suppressDirty;
            _suppressDirty = true;
            try
            {
                _generalDoc = new PlistDocument();
                PopulateModuleManagementList();
                bool nySupFresh = !IsModuleEnabledForTest("Generic-NewYale-cin");
                _generalDoc.SetString("PrimaryInputMethod", "Generic-NewYale-cin");
                PopulateModuleManagementList();
                bool nyUpgKept = IsModuleEnabledForTest("Generic-NewYale-cin");
                _generalDoc = new PlistDocument();
                _generalDoc.SetArray("ModulesSuppressedFromUI", new List<string>());
                PopulateModuleManagementList();
                bool nyEmptyKept = IsModuleEnabledForTest("Generic-NewYale-cin");
                if (!nySupFresh || !nyUpgKept || !nyEmptyKept) return false;
            }
            finally
            {
                _generalDoc = savedGenDoc;
                PopulateModuleManagementList();
                SelectComboByKey(_cmbPrimaryIm, savedPrimaryIm);
                _suppressDirty = prevSupDirty;
            }

            // 3. Verify 1st-time safe global shortcut defaults & SmartCantonese/Mixed/Pinyin defaults
            Label cantoHeadingLbl = (_tabCantonese.Controls.Count > 0 && _tabCantonese.Controls[0].Controls.Count > 0)
                ? (_tabCantonese.Controls[0].Controls[0] as Label)
                : null;
            string expectedCantoHeading = T("智慧粵語設定", "智慧粤语设置", "Smart Cantonese Settings");
            if (cantoHeadingLbl == null || !string.Equals(cantoHeadingLbl.Text, expectedCantoHeading, StringComparison.Ordinal) ||
                IsShiftToggleCheckedForTest() || IsCapsLockAlphaCheckedForTest() ||
                SelectedComboKey(_cmbSimpToggleKey, "BAD") != "" ||
                SelectedComboKey(_cmbRepeatCommitKey, "BAD") != "" ||
                SelectedComboKey(_cmbOneKeyTrigger, "BAD") != "" ||
                _cmbCantoScheme.Items.Count != 5 ||
                !string.Equals(((KeyValuePair<string, string>)_cmbCantoScheme.Items[0]).Key, "NewYale", StringComparison.Ordinal) ||
                !string.Equals(((KeyValuePair<string, string>)_cmbCantoScheme.Items[4]).Key, "Jyutping", StringComparison.Ordinal) ||
                SelectedComboKey(_cmbCantoScheme, "") != "NewYale" ||
                !_chkCantoFuzzy.Checked ||
                !_chkCantoInitialAbbrev.Checked ||
                !_chkCantoMixedAbbrev.Checked ||
                !_chkCantoShiftUppercase.Checked || !_chkCantoDynamicFreq.Checked ||
                _chkCantoNumericTones.Checked || !_chkShowFloatingBar.Checked ||
                SelectedComboKey(_cmbCantoSpaceMode, "") != "NextPage" ||
                _cmbBlendedSpaceMode == null || SelectedComboKey(_cmbBlendedSpaceMode, "") != "NextPage" ||
                _cmbPinyinSpaceMode == null || SelectedComboKey(_cmbPinyinSpaceMode, "") != "NextPage" ||
                _lblPhraseScopeNote == null || string.IsNullOrWhiteSpace(_lblPhraseScopeNote.Text)) return false;
            int revJpIdx = -1;
            int revCj3Idx = -1;
            int revCj5Idx = -1;
            int revBuiltInCount = 0;
            for (int ri = 0; ri < _cmbReverseLookup.Items.Count; ++ri)
            {
                var rkv = (KeyValuePair<string, string>)_cmbReverseLookup.Items[ri];
                if (rkv.Key == "ReverseLookup-Cantonese-Jyutping") revJpIdx = ri;
                if (rkv.Key == "ReverseLookup-Generic-cj-cin") revCj3Idx = ri;
                if (rkv.Key == "ReverseLookup-Generic-cj5-hk-cin") revCj5Idx = ri;
                if (rkv.Key == "ReverseLookup-Generic-Relaxhk-cin" &&
                    (rkv.Value.IndexOf("鬆馳粵拼", StringComparison.Ordinal) >= 0 ||
                     rkv.Value.IndexOf("松驰粤拼", StringComparison.Ordinal) >= 0))
                {
                    return false;
                }
                if (!rkv.Key.StartsWith("ReverseLookup-Generic-", StringComparison.Ordinal) ||
                    rkv.Key == "ReverseLookup-Generic-NewYale-cin" ||
                    rkv.Key == "ReverseLookup-Generic-Relaxhk-cin" ||
                    rkv.Key == "ReverseLookup-Generic-cj5-hk-cin" ||
                    rkv.Key == "ReverseLookup-Generic-cj-cin" ||
                    rkv.Key == "ReverseLookup-Generic-stroke5-cin")
                {
                    revBuiltInCount++;
                }
            }
            if (revJpIdx != revBuiltInCount - 1 || revCj3Idx < 0 || revCj5Idx < 0 || revCj3Idx >= revCj5Idx) return false;

            // 3b. Verify unified Tab 2 (Mixed & Tables) contextual detail views: BlendedMixed first,
            //     Cantonese .cin (hides MaximumRadicalLength), Cangjie/Quick (shows CharacterSet BIG5-HKSCS), Stroke5 (Numpad + UIOJKL)
            SelectPage(_tabMixedAndTables);
            if (_lstGenericModules.Items.Count < 8 ||
                !(_lstGenericModules.Items[0] is ModuleListItem) ||
                !string.Equals(((ModuleListItem)_lstGenericModules.Items[0]).Id, "BlendedMixed", StringComparison.Ordinal))
            {
                return false;
            }
            if (!SelectGenericModuleForTest("BlendedMixed") || !_blendedGroupVisible ||
                _lnkGeneralAssocEn == null || !_lnkGeneralAssocEn.Enabled || _lnkGeneralAssocEn.UseMnemonic ||
                _lnkGeneralAssocEn.Links.Count != 1 || !_tabMixedAndTables.Contains(_lnkGeneralAssocEn) ||
                string.IsNullOrWhiteSpace(_lblBlendedGlobalStatus.Text))
            {
                return false;
            }
            if (!SelectGenericModuleForTest("Generic-Relaxhk-cin") ||
                _lblGenericSubtitle == null ||
                _lblGenericSubtitle.Text.IndexOf("Keith Li", StringComparison.Ordinal) < 0 ||
                (_lblGenericSubtitle.Text.IndexOf("Yale", StringComparison.OrdinalIgnoreCase) < 0 &&
                 _lblGenericSubtitle.Text.IndexOf("耶魯", StringComparison.Ordinal) < 0 &&
                 _lblGenericSubtitle.Text.IndexOf("耶鲁", StringComparison.Ordinal) < 0) ||
                _lblGenericSubtitle.Text.IndexOf("粵拼", StringComparison.Ordinal) >= 0 ||
                _lblGenericSubtitle.Text.IndexOf("粤拼", StringComparison.Ordinal) >= 0 ||
                !_rbGenComposeLive.Checked ||
                _genMaxLenVisible ||
                _genCharSetVisible ||
                IsStroke5NumpadGroupVisibleForTest())
            {
                return false;
            }
            if (!SelectGenericModuleForTest("Generic-NewYale-cin") ||
                _lblGenericSubtitle == null ||
                (_lblGenericSubtitle.Text.IndexOf("Yale", StringComparison.OrdinalIgnoreCase) < 0 &&
                 _lblGenericSubtitle.Text.IndexOf("耶魯", StringComparison.Ordinal) < 0 &&
                 _lblGenericSubtitle.Text.IndexOf("耶鲁", StringComparison.Ordinal) < 0) ||
                !_rbGenComposeLive.Checked ||
                _genMaxLenVisible ||
                _genCharSetVisible ||
                IsStroke5NumpadGroupVisibleForTest())
            {
                return false;
            }
            if (!SelectGenericModuleForTest("Generic-cj-cin") ||
                !_genCharSetVisible ||
                EffectiveCharacterSetKey(_cmbGenCharSet) != "BIG5-HKSCS" ||
                _chkGenShiftUppercase.Checked)
            {
                return false;
            }
            if (!SelectGenericModuleForTest("Generic-simplex5-hk-cin") ||
                !_genCharSetVisible ||
                EffectiveCharacterSetKey(_cmbGenCharSet) != "BIG5-HKSCS" ||
                !_chkGenDynamicFreq.Checked)
            {
                return false;
            }
            if (!SelectGenericModuleForTest("Generic-stroke5-cin") ||
                _lblGenericSubtitle == null ||
                _lblGenericSubtitle.Text.IndexOf("jklui", StringComparison.OrdinalIgnoreCase) < 0 ||
                _lblGenericSubtitle.Text.IndexOf("uiojkl", StringComparison.OrdinalIgnoreCase) < 0 ||
                !_rbGenComposeLive.Checked ||
                !IsStroke5NumpadGroupVisibleForTest() ||
                _chkGenStroke5Uiojkl == null ||
                _chkGenStroke5Uiojkl.Checked ||
                _chkGenStroke5Numpad == null ||
                _chkGenStroke5Numpad.Checked)
            {
                return false;
            }
            _chkGenStroke5Uiojkl.Checked = true;
            bool uiojklSaved = _genericDocs["Generic-stroke5-cin"].GetBool("UseUiojklStrokeKeys", false);
            _chkGenStroke5Uiojkl.Checked = false;
            if (!uiojklSaved || _genericDocs["Generic-stroke5-cin"].GetBool("UseUiojklStrokeKeys", false))
            {
                return false;
            }
            SelectGenericModuleForTest("BlendedMixed");
            ClearDirty();

            // 4. Verify single-home General Associated Phrases gating
            SelectPage(_tabGeneral);
            if (_chkAssociatedPhrase == null || _cmbAssociatedPhraseMode == null || _chkAssociatedPhraseSpacePages == null)
            {
                return false;
            }
            bool origAssoc = _chkAssociatedPhrase.Checked;
            string origAssocMode = SelectedComboKey(_cmbAssociatedPhraseMode, "Cantonese");
            _chkAssociatedPhrase.Checked = true;
            bool assocEnabledOk = _cmbAssociatedPhraseMode.Enabled && _chkAssociatedPhraseSpacePages.Enabled;
            SelectComboByKey(_cmbAssociatedPhraseMode, "Written");
            bool assocModeChanged = SelectedComboKey(_cmbAssociatedPhraseMode, "") == "Written";
            _chkAssociatedPhrase.Checked = false;
            bool assocDisabledOk = !_cmbAssociatedPhraseMode.Enabled && !_chkAssociatedPhraseSpacePages.Enabled;
            _chkAssociatedPhrase.Checked = origAssoc;
            SelectComboByKey(_cmbAssociatedPhraseMode, origAssocMode);
            if (!assocEnabledOk || !assocModeChanged || !assocDisabledOk)
                return false;

            // 5. Verify built-in symbols populate Tab 5 (when system lexicon exists), show read-only guidance banner,
            //    and keep controls disabled; if lexicon is absent, verify explicit K-LAW-06 warning banner appears.
            SelectPage(_tabSnippets);
            if (File.Exists(_systemDbPath))
            {
                if (_builtInCannedCategories.Count == 0 || _lstSnippetCategories.Items.Count == 0 || _snippetLexiconWarningVisible)
                {
                    return false;
                }
                int builtInIdx = -1;
                for (int i = 0; i < _lstSnippetCategories.Items.Count; ++i)
                {
                    var ce = _lstSnippetCategories.Items[i] as CannedCategoryEntry;
                    if (ce != null && ce.IsBuiltIn)
                    {
                        builtInIdx = i;
                        break;
                    }
                }
                if (builtInIdx < 0) return false;
                _lstSnippetCategories.SelectedIndex = builtInIdx;
                if (_lstSnippetItems.Items.Count == 0 || _btnSnippetRemCat.Enabled || _btnSnippetAddItem.Enabled ||
                    !_snippetReadOnlyInfoVisible)
                {
                    return false;
                }

                // 6. Verify NewYale/Yale scheme-aware Phrase Editor round-trip & Edit/Delete selection gating
                SelectPage(_tabPhrases);
                if (_phraseGrid.Rows.Count == 0 && (_btnPhraseEdit.Enabled || _btnPhraseDelete.Enabled))
                {
                    return false;
                }
                SelectComboByKey(_cmbCantoScheme, "NewYale");
                SelectComboByKey(_cmbPhraseReadingMode, "Cantonese");
                _userEditedReading = false;
                _txtNewPhrase.Text = "\u771F\u4FC2"; // 真係
                string newYaleAuto = (_txtNewReading.Text ?? string.Empty).Trim();
                if (!string.Equals(newYaleAuto, "jan hai", StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                SelectComboByKey(_cmbCantoScheme, "Yale");
                string yaleAuto = (_txtNewReading.Text ?? string.Empty).Trim();
                if (!string.Equals(yaleAuto, "jan hai", StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                SelectComboByKey(_cmbCantoScheme, "Jyutping");
                string jpAuto = (_txtNewReading.Text ?? string.Empty).Trim();
                if (!string.Equals(jpAuto, "zan hai", StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                SelectComboByKey(_cmbCantoScheme, "NewYale");
                if (!string.Equals((_txtNewReading.Text ?? string.Empty).Trim(), "jan hai", StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                AddUserPhrase();
                bool storedCanonicalZanHai = false;
                for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                {
                    if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u771F\u4FC2", StringComparison.Ordinal))
                    {
                        var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                        storedCanonicalZanHai = (key != null && string.Equals(key.Reading, "\u7CB5:zan,hai", StringComparison.Ordinal));
                        _phraseGrid.ClearSelection();
                        _phraseGrid.Rows[r].Selected = true;
                        DeleteSelectedPhrase();
                        break;
                    }
                }
                if (!storedCanonicalZanHai) return false;

                // 6a. Verify Hanyu Pinyin Phrase Editor round-trip ("衞生" -> auto-fills "@PINYIN:" -> stored as "拼:wei,sheng")
                SelectComboByKey(_cmbPhraseReadingMode, "Pinyin");
                _userEditedReading = false;
                _txtNewPhrase.Text = "\u885E\u751F"; // 衞生
                string pyAuto = (_txtNewReading.Text ?? string.Empty).Trim();
                if (string.IsNullOrEmpty(pyAuto) || pyAuto.IndexOf(' ') < 0)
                {
                    return false;
                }
                AddUserPhrase();
                bool storedCanonicalWeiSheng = false;
                for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                {
                    if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u885E\u751F", StringComparison.Ordinal))
                    {
                        var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                        storedCanonicalWeiSheng = (key != null && string.Equals(key.Reading, "\u62FC:wei,sheng", StringComparison.Ordinal));
                        _phraseGrid.ClearSelection();
                        _phraseGrid.Rows[r].Selected = true;
                        DeleteSelectedPhrase();
                        break;
                    }
                }
                SelectComboByKey(_cmbPhraseReadingMode, "Cantonese");
                if (!storedCanonicalWeiSheng) return false;

                // 6b. Wave 2B C-M10: Verify CreateEditPhraseDialog displays Yale ("jan", "hai") for "真係" ("粵:zan,hai"),
                //     saves without corrupting Yale `jan` into Jyutping `jan`, rejects retired abbreviation prefix,
                //     and handles "粵調:" cleanly.
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, "\u771F\u4FC2", "yale:jan,hai") == 0)
                    return false;
                Func<Control, List<ComboBox>> collectCombos = null;
                collectCombos = (rootCtrl) =>
                {
                    var found = new List<ComboBox>();
                    foreach (Control child in rootCtrl.Controls)
                    {
                        var cb = child as ComboBox;
                        if (cb != null) found.Add(cb);
                        if (child.HasChildren) found.AddRange(collectCombos(child));
                    }
                    return found;
                };
                using (Form editYaleDlg = CreateEditPhraseDialog(new PhraseRowKey("\u771F\u4FC2", "\u7CB5:zan,hai")))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(editYaleDlg);
                        List<ComboBox> cbs = collectCombos(editYaleDlg);
                        if (cbs.Count != 2 ||
                            !string.Equals(cbs[0].Text, "jan", StringComparison.Ordinal) ||
                            !string.Equals(cbs[1].Text, "hai", StringComparison.Ordinal) ||
                            !cbs[0].Items.Contains("jan"))
                        {
                            return false;
                        }
                        var saveBtn = editYaleDlg.AcceptButton as Button;
                        if (saveBtn == null) return false;
                        saveBtn.PerformClick();
                        if (editYaleDlg.DialogResult != DialogResult.OK) return false;
                    }
                    finally
                    {
                        editYaleDlg.Hide();
                    }
                }
                RefreshPhraseGrid();
                bool editPreservedZanHai = false;
                for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                {
                    if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u771F\u4FC2", StringComparison.Ordinal))
                    {
                        var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                        editPreservedZanHai = (key != null && string.Equals(key.Reading, "\u7CB5:zan,hai", StringComparison.Ordinal));
                        break;
                    }
                }
                PhraseNative.KeyKeyPhrase_DeletePhrase(_userPhraseDbPath, "\u771F\u4FC2", "\u7CB5:zan,hai");
                if (!editPreservedZanHai) return false;

                // Verify retired abbreviation prefix is rejected while "粵調:" (toned) edit round-trips cleanly
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, "\u5514\u8A72\u6652", "ca:mgs") != 0)
                    return false;

                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, "\u65E5", "\u7CB5\u8ABF:jat6") == 0)
                    return false;
                using (Form editTonedDlg = CreateEditPhraseDialog(new PhraseRowKey("\u65E5", "\u7CB5\u8ABF:jat6")))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(editTonedDlg);
                        List<ComboBox> cbs = collectCombos(editTonedDlg);
                        var saveBtn = editTonedDlg.AcceptButton as Button;
                        if (cbs.Count != 1 || cbs[0].Text != "jat6" || saveBtn == null) return false;
                        saveBtn.PerformClick();
                        if (editTonedDlg.DialogResult != DialogResult.OK) return false;
                    }
                    finally
                    {
                        editTonedDlg.Hide();
                    }
                }
                RefreshPhraseGrid();
                bool editPreservedToned = false;
                for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                {
                    if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u65E5", StringComparison.Ordinal))
                    {
                        var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                        editPreservedToned = (key != null && string.Equals(key.Reading, "\u7CB5\u8ABF:jat6", StringComparison.Ordinal));
                        break;
                    }
                }
                PhraseNative.KeyKeyPhrase_DeletePhrase(_userPhraseDbPath, "\u65E5", "\u7CB5\u8ABF:jat6");
                if (!editPreservedToned) return false;
                RefreshPhraseGrid();
            }

            else if (!_snippetLexiconWarningVisible)
            {
                return false;
            }

            // 7. Wave 3 C-m7: Last-module uncheck rejection must NOT mark dirty, and custom
            //    CandidateSelectionKeys must survive PopulateControls() without resetting to preset 0.
            var savedChecks = new bool[_chkModules.Items.Count];
            for (int i = 0; i < _chkModules.Items.Count; ++i)
            {
                savedChecks[i] = _chkModules.GetItemChecked(i);
            }
            for (int i = 1; i < _chkModules.Items.Count; ++i)
            {
                if (_chkModules.GetItemChecked(i)) _chkModules.SetItemChecked(i, false);
            }
            if (!_chkModules.GetItemChecked(0)) _chkModules.SetItemChecked(0, true);
            ClearDirty();
            _chkModules.SetItemChecked(0, false);
            bool lastModuleGuardClean = _chkModules.GetItemChecked(0) && !IsApplyEnabledForTest();
            for (int i = 0; i < savedChecks.Length; ++i)
            {
                if (_chkModules.GetItemChecked(i) != savedChecks[i]) _chkModules.SetItemChecked(i, savedChecks[i]);
            }
            ClearDirty();
            if (!lastModuleGuardClean) return false;

            string origCantoSelKeys = _cantoneseDoc.GetString("CandidateSelectionKeys", "1234567890");
            string origSmartSelKeys = _smartDoc.GetString("CandidateSelectionKeys", "123456789");
            _cantoneseDoc.SetString("CandidateSelectionKeys", "qwertasdf");
            _smartDoc.SetString("CandidateSelectionKeys", "12345");
            _suppressDirty = true;
            try
            {
                PopulateControls();
            }
            finally
            {
                _suppressDirty = false;
            }
            bool customSelKeysPreserved =
                string.Equals(Convert.ToString(_cmbCantoSelKeys.SelectedItem), "qwertasdf", StringComparison.Ordinal) &&
                string.Equals(Convert.ToString(_cmbSelKeys.SelectedItem), "12345", StringComparison.Ordinal);
            _cantoneseDoc.SetString("CandidateSelectionKeys", origCantoSelKeys);
            _smartDoc.SetString("CandidateSelectionKeys", origSmartSelKeys);
            _cmbCantoSelKeys.Items.Remove("qwertasdf");
            _cmbSelKeys.Items.Remove("12345");
            _suppressDirty = true;
            try
            {
                PopulateControls();
            }
            finally
            {
                _suppressDirty = false;
            }
            if (!customSelKeysPreserved) return false;

            // 8. Wave 3 C-m7 & C-m8: Disk-committed .cin import via IPC/drag-drop must preserve clean
            //    dirty state (Apply stays disabled) and unsuppress mixed-case prior ModulesSuppressedFromUI entries.
            string tempCinSrc = Path.Combine(Path.GetTempPath(), "HKTestCase.cin");
            try
            {
                File.WriteAllText(
                    tempCinSrc,
                    "%gen_inp\r\n%ename HKTestCase\r\n%cname 測試表\r\n%selkey 123456789\r\n%keyname begin\r\na 日\r\n%keyname end\r\n%chardef begin\r\na 日\r\n%chardef end\r\n",
                    new UTF8Encoding(false));
                string expectedCinId = CinHelper.ModuleIdFromFileName("HKTestCase.cin");
                string generalPathForCin = PlistStore.PathForModule(_userDir);
                bool hadGeneralPlistOnDisk = File.Exists(generalPathForCin);
                PlistDocument origGeneralDoc = PlistStore.Load(generalPathForCin);
                bool hadSupKey = origGeneralDoc.Arrays.ContainsKey("ModulesSuppressedFromUI");
                List<string> origSup = origGeneralDoc.GetArray("ModulesSuppressedFromUI");
                List<string> seededSup = new List<string>(origSup);
                seededSup.Add(expectedCinId.ToUpperInvariant());
                origGeneralDoc.SetArray("ModulesSuppressedFromUI", seededSup);
                PlistStore.SaveAtomic(generalPathForCin, origGeneralDoc);
                _generalDoc = PlistStore.Load(generalPathForCin);

                ClearDirty();
                HandleIpcCommand("IMPORT_CIN:" + tempCinSrc);
                bool ipcCleanApply = !IsApplyEnabledForTest();
                bool cinInstalledAndChecked = false;
                for (int i = 0; i < _chkModules.Items.Count; ++i)
                {
                    var modItem = _chkModules.Items[i] as ModuleListItem;
                    if (modItem != null && string.Equals(modItem.Id, expectedCinId, StringComparison.OrdinalIgnoreCase))
                    {
                        cinInstalledAndChecked = _chkModules.GetItemChecked(i);
                        break;
                    }
                }
                List<string> afterImportSup = PlistStore.Load(generalPathForCin).GetArray("ModulesSuppressedFromUI");
                bool unsuppressedCaseInsensitive = !afterImportSup.Exists(
                    x => string.Equals(x, expectedCinId, StringComparison.OrdinalIgnoreCase));

                // Clean removal must keep Apply disabled; pre-existing dirty state must remain enabled.
                ClearDirty();
                CinHelper.RemoveInstalledCin(_userDir, expectedCinId);
                _genericDocs.Remove(expectedCinId);
                ApplyCinInventoryRefreshPreservingDirty(null, null, false, false);
                bool removeCleanApply = !IsApplyEnabledForTest();

                if (!hadGeneralPlistOnDisk)
                {
                    try { if (File.Exists(generalPathForCin)) File.Delete(generalPathForCin); } catch { }
                    _generalDoc = PlistStore.Load(generalPathForCin);
                }
                else
                {
                    if (hadSupKey)
                    {
                        origGeneralDoc.SetArray("ModulesSuppressedFromUI", origSup);
                    }
                    else
                    {
                        origGeneralDoc.Arrays.Remove("ModulesSuppressedFromUI");
                    }
                    PlistStore.SaveAtomic(generalPathForCin, origGeneralDoc);
                    _generalDoc = PlistStore.Load(generalPathForCin);
                }
                RefreshAfterCinInventoryChanged(null);
                SelectPage(_tabGeneral);

                if (!ipcCleanApply || !cinInstalledAndChecked || !unsuppressedCaseInsensitive || !removeCleanApply)
                {
                    return false;
                }
            }
            finally
            {
                try { if (File.Exists(tempCinSrc)) File.Delete(tempCinSrc); } catch { }
            }

            // 9. Post-v1.0.13 CodeRabbit hardening: custom non-preset UseOverrideTable values in .plist
            //    must survive PopulateControls / Generic pane option edits without mutating ComboBox.Items,
            //    and selecting any preset (including index 0 Full-Width) must clear the custom Tag cleanly.
            string origCantoPunct = _cantoneseDoc.GetString("UseOverrideTable", string.Empty);
            PlistDocument nyDocForPunct = _genericDocs["Generic-NewYale-cin"];
            string origNyPunct = nyDocForPunct.GetString("UseOverrideTable", string.Empty);
            bool origNyDynFreq = nyDocForPunct.GetBool("UseDynamicFrequency", true);
            _cantoneseDoc.SetString("UseOverrideTable", "Punctuations-custom-canto-cin");
            nyDocForPunct.SetString("UseOverrideTable", "Punctuations-custom-gen-cin");
            _suppressDirty = true;
            try
            {
                PopulateControls();
            }
            finally
            {
                _suppressDirty = false;
            }
            bool customCantoPreserved =
                _cmbCantoPunctStyle.Items.Count == 3 &&
                _cmbCantoPunctStyle.SelectedIndex == -1 &&
                string.Equals(EffectivePunctuationStyleKey(_cmbCantoPunctStyle), "Punctuations-custom-canto-cin", StringComparison.Ordinal);
            SelectPage(_tabMixedAndTables);
            bool customGenSelected = SelectGenericModuleForTest("Generic-NewYale-cin");
            bool customGenLoaded =
                customGenSelected &&
                _cmbGenPunctStyle.Items.Count == 3 &&
                _cmbGenPunctStyle.SelectedIndex == -1 &&
                string.Equals(EffectivePunctuationStyleKey(_cmbGenPunctStyle), "Punctuations-custom-gen-cin", StringComparison.Ordinal);
            _chkGenDynamicFreq.Checked = !origNyDynFreq;
            bool customGenSurvivedOtherEdit =
                string.Equals(nyDocForPunct.GetString("UseOverrideTable", string.Empty), "Punctuations-custom-gen-cin", StringComparison.Ordinal);
            _cmbGenPunctStyle.SelectedIndex = 0; // Explicitly pick Full-Width preset (index 0)
            bool customGenClearedToPreset0 =
                _cmbGenPunctStyle.Tag == null &&
                string.Equals(nyDocForPunct.GetString("UseOverrideTable", "x"), string.Empty, StringComparison.Ordinal);
            _cmbCantoPunctStyle.SelectedIndex = 2; // Explicitly pick Half-Width preset (index 2)
            bool customCantoClearedToPreset2 =
                _cmbCantoPunctStyle.Tag == null &&
                string.Equals(EffectivePunctuationStyleKey(_cmbCantoPunctStyle), "Punctuations-cj-halfwidth-cin", StringComparison.Ordinal);

            _cantoneseDoc.SetString("UseOverrideTable", origCantoPunct);
            nyDocForPunct.SetString("UseOverrideTable", origNyPunct);
            nyDocForPunct.SetBool("UseDynamicFrequency", origNyDynFreq);
            _suppressDirty = true;
            try
            {
                PopulateControls();
            }
            finally
            {
                _suppressDirty = false;
            }
            SelectPage(_tabGeneral);
            if (!customCantoPreserved || !customGenLoaded || !customGenSurvivedOtherEdit ||
                !customGenClearedToPreset0 || !customCantoClearedToPreset2)
            {
                return false;
            }

            ClearDirty();
            return true;
        }

        public bool IsAboutTabSelectedForTest()
        {
            return _activePage == _tabAbout;
        }

        public void TriggerIpcForTest(string cmd)
        {
            if (!IsHandleCreated)
            {
                IntPtr unused = Handle;
            }
            HandleIpcCommand(cmd);
        }

        public void SetSimulatedUpdateAvailableForTest(string version, string releaseUrl)
        {
            ApplyUpdateAvailableUi(new UpdateCheckResult
            {
                Status = UpdateCheckStatus.UpdateAvailable,
                CurrentVersion = UpdateChecker.GetCurrentVersion(),
                LatestVersion = version,
                ReleasePageUrl = releaseUrl,
                SetupAssetName = "KeyKeyWin-Setup-" + version + ".exe",
                SetupDownloadUrl = "https://github.com/keithligh/KeyKeyWin/releases/download/v" + version + "/KeyKeyWin-Setup-" + version + ".exe",
                SetupAssetSize = 14 * 1024 * 1024,
                Sha256SumsDownloadUrl = "https://github.com/keithligh/KeyKeyWin/releases/download/v" + version + "/SHA256SUMS.txt"
            });
        }

        public void ResetUpdateUiForTest()
        {
            AbortAndDetachUpdateOperation();
            ApplyUpdateIdleUi();
        }

        public bool TestCancelDownloadPreservesPendingReleaseForTest()
        {
            var tcs = new TaskCompletionSource<VerifiedInstallerResult>();
            bool tokenRegisteredAfterCancelCheck = false;
            try
            {
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                SelectPage(_tabAbout);
                SetSimulatedUpdateAvailableForTest("1.0.7", "https://github.com/keithligh/KeyKeyWin/releases/tag/v1.0.7");

                _updateDownloadOverrideForTest = (info, prog, ct) =>
                {
                    CancellationTokenRegistration reg = ct.Register(() =>
                    {
                        // Verify registering a second callback on ct during cancellation does not throw ObjectDisposedException
                        using (ct.Register(() => { }))
                        {
                            tokenRegisteredAfterCancelCheck = true;
                        }
                        tcs.TrySetCanceled();
                    });
                    tcs.Task.ContinueWith(_ => reg.Dispose());
                    return tcs.Task;
                };

                Task downloadTask = BeginDownloadAndUpgradeCoreAsync();
                Application.DoEvents();
                if (!_updateBusy || _btnCheckUpdate == null || !_btnCheckUpdate.Enabled)
                {
                    return false;
                }

                // Trigger Cancel Download via the real button click handler
                _btnCheckUpdate.PerformClick();
                var sw = Stopwatch.StartNew();
                while (!downloadTask.IsCompleted && sw.ElapsedMilliseconds < 3000)
                {
                    Application.DoEvents();
                    System.Threading.Thread.Sleep(5);
                }

                return downloadTask.IsCompleted &&
                       !downloadTask.IsFaulted &&
                       tokenRegisteredAfterCancelCheck &&
                       !_updateBusy &&
                       _pendingUpdate != null &&
                       string.Equals(_pendingUpdate.LatestVersion, "1.0.7", StringComparison.Ordinal) &&
                       _btnInstallUpdate != null && _btnInstallUpdate.Visible && _btnInstallUpdate.Enabled &&
                       _btnCheckUpdate != null && _btnCheckUpdate.Enabled &&
                       _prgUpdate != null && !_prgUpdate.Visible;
            }
            finally
            {
                _updateDownloadOverrideForTest = null;
                tcs.TrySetCanceled();
                ResetUpdateUiForTest();
                Hide();
            }
        }

        public bool TestLaunchFailureShowsDistinctMessageForTest()
        {
            try
            {
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                SelectPage(_tabAbout);
                SetSimulatedUpdateAvailableForTest("1.0.7", "https://github.com/keithligh/KeyKeyWin/releases/tag/v1.0.7");
                string missingExe = Path.Combine(Path.GetTempPath(), "keykey-missing-" + Guid.NewGuid().ToString("N") + ".exe");

                _updateDownloadOverrideForTest = (info, prog, ct) => Task.FromResult(new VerifiedInstallerResult
                {
                    InstallerPath = missingExe,
                    StageDirectory = Path.GetTempPath(),
                    VerifiedSha256Hex = new string('a', 64),
                    FileBytes = 4096
                });

                Task downloadTask = BeginDownloadAndUpgradeCoreAsync();
                var sw = Stopwatch.StartNew();
                while (!downloadTask.IsCompleted && sw.ElapsedMilliseconds < 3000)
                {
                    Application.DoEvents();
                    System.Threading.Thread.Sleep(5);
                }

                string status = _lblUpdateStatus != null ? (_lblUpdateStatus.Text ?? "") : "";
                bool hasLaunchMsg = status.IndexOf("無法自動啟動", StringComparison.Ordinal) >= 0 ||
                                    status.IndexOf("无法自动启动", StringComparison.Ordinal) >= 0 ||
                                    status.IndexOf("could not be launched", StringComparison.OrdinalIgnoreCase) >= 0;
                bool hasFalseDownloadErr = status.IndexOf("下載或 SHA-256 驗證失敗", StringComparison.Ordinal) >= 0 ||
                                           status.IndexOf("下载或 SHA-256 验证失败", StringComparison.Ordinal) >= 0 ||
                                           status.IndexOf("Download or SHA-256 verification failed", StringComparison.OrdinalIgnoreCase) >= 0;

                return downloadTask.IsCompleted &&
                       !downloadTask.IsFaulted &&
                       !_updateBusy &&
                       hasLaunchMsg &&
                       !hasFalseDownloadErr &&
                       _btnInstallUpdate != null && _btnInstallUpdate.Enabled &&
                       _btnCheckUpdate != null && _btnCheckUpdate.Enabled;
            }
            finally
            {
                _updateDownloadOverrideForTest = null;
                ResetUpdateUiForTest();
                Hide();
            }
        }

        public void SetShiftCommitRawAsciiForTest(bool enabled)
        {
            if (enabled && _cmbAlphaToggleKey != null)
            {
                SelectComboByKey(_cmbAlphaToggleKey, "Shift");
            }
            if (_chkShiftCommitRawAscii != null)
            {
                _chkShiftCommitRawAscii.Checked = enabled;
            }
        }

        public void SetShiftToggleForTest(bool enabled)
        {
            if (_cmbAlphaToggleKey != null)
            {
                if (enabled)
                {
                    SelectComboByKey(_cmbAlphaToggleKey, "Shift");
                }
                else if (IsShiftToggleCheckedForTest())
                {
                    SelectComboByKey(_cmbAlphaToggleKey, "");
                }
            }
        }

        public void SetCapsLockAlphaForTest(bool enabled)
        {
            if (_cmbAlphaToggleKey != null)
            {
                if (enabled)
                {
                    SelectComboByKey(_cmbAlphaToggleKey, "CapsLock");
                }
                else if (IsCapsLockAlphaCheckedForTest())
                {
                    SelectComboByKey(_cmbAlphaToggleKey, "");
                }
            }
        }

        public bool IsShiftToggleCheckedForTest()
        {
            return _cmbAlphaToggleKey != null &&
                   string.Equals(SelectedComboKey(_cmbAlphaToggleKey, ""), "Shift", StringComparison.Ordinal);
        }

        public bool IsShiftCommitRawAsciiCheckedForTest()
        {
            return _chkShiftCommitRawAscii != null && _chkShiftCommitRawAscii.Checked;
        }

        public bool IsCapsLockAlphaCheckedForTest()
        {
            return _cmbAlphaToggleKey != null &&
                   string.Equals(SelectedComboKey(_cmbAlphaToggleKey, ""), "CapsLock", StringComparison.Ordinal);
        }

        public bool IsInitialModeComboEnabledForTest()
        {
            return _cmbInitialMode != null && _cmbInitialMode.Enabled;
        }

        public bool IsInitialModeCapsHintVisibleForTest()
        {
            if (_lblInitialModeCapsHint == null) return false;
            return Visible ? _lblInitialModeCapsHint.Visible : _initialModeCapsHintVisible;
        }

        public void SetInitialModeForTest(string modeKey)
        {
            if (_cmbInitialMode != null)
            {
                SelectComboByKey(_cmbInitialMode, modeKey);
            }
        }

        public string GetInitialModeForTest()
        {
            return _cmbInitialMode != null ? SelectedComboKey(_cmbInitialMode, "Chinese") : "Chinese";
        }

        public void SetShiftSpaceFullWidthForTest(bool enabled)
        {
            if (_chkShiftSpaceFullWidth != null)
            {
                _chkShiftSpaceFullWidth.Checked = enabled;
            }
        }

        public bool IsShiftSpaceFullWidthCheckedForTest()
        {
            return _chkShiftSpaceFullWidth != null && _chkShiftSpaceFullWidth.Checked;
        }

        public void SetAssociatedPhraseSpacePagesForTest(bool enabled)
        {
            if (_chkAssociatedPhraseSpacePages != null)
            {
                _chkAssociatedPhraseSpacePages.Checked = enabled;
            }
        }

        public bool IsAssociatedPhraseSpacePagesCheckedForTest()
        {
            return _chkAssociatedPhraseSpacePages != null && _chkAssociatedPhraseSpacePages.Checked;
        }

        public bool IsAssociatedPhraseSpacePagesEnabledForTest()
        {
            return _chkAssociatedPhraseSpacePages != null && _chkAssociatedPhraseSpacePages.Enabled;
        }

        public void SetCantoShowPronunciationForTest(bool enabled)
        {
            if (_chkCantoShowPronunciation != null)
            {
                _chkCantoShowPronunciation.Checked = enabled;
            }
        }

        public bool IsCantoShowPronunciationCheckedForTest()
        {
            return _chkCantoShowPronunciation != null && _chkCantoShowPronunciation.Checked;
        }

        public bool TestAuthorCreditLinksForTest()
        {
            if (_cmbUiLang == null || _cmbUiLang.Items.Count < 1 ||
                !(_cmbUiLang.Items[0] is KeyValuePair<string, string>) ||
                !string.Equals(((KeyValuePair<string, string>)_cmbUiLang.Items[0]).Key, "zh-HK", StringComparison.Ordinal) ||
                !string.Equals(((KeyValuePair<string, string>)_cmbUiLang.Items[0]).Value, "繁體中文", StringComparison.Ordinal))
            {
                return false;
            }
            return _lnkAuthorCredit != null &&
                   _lnkAuthorCredit.Text.IndexOf("Keith Li", StringComparison.Ordinal) >= 0 &&
                   _lnkAuthorCredit.Text.IndexOf("linkedin.com", StringComparison.OrdinalIgnoreCase) < 0 &&
                   _lnkAuthorCredit.Links.Count == 2 &&
                   string.Equals(_lnkAuthorCredit.Text.Substring(_lnkAuthorCredit.Links[0].Start, _lnkAuthorCredit.Links[0].Length), "LinkedIn", StringComparison.Ordinal) &&
                   string.Equals(_lnkAuthorCredit.Links[0].LinkData as string, "https://www.linkedin.com/in/keithlihk/", StringComparison.Ordinal) &&
                   string.Equals(_lnkAuthorCredit.Text.Substring(_lnkAuthorCredit.Links[1].Start, _lnkAuthorCredit.Links[1].Length), "keithli.com", StringComparison.Ordinal) &&
                   string.Equals(_lnkAuthorCredit.Links[1].LinkData as string, "https://keithli.com/", StringComparison.Ordinal);
        }

        public void VerifyAllTabsAndDialogsLayoutForTest()
        {
            Action<string> verifyAllViews = (variantTag) =>
            {
                string scaleStr = _dpiScale.ToString("0.00", CultureInfo.InvariantCulture);
                using (Font tabFont = WinFormsDpiHelper.CreateFont("Microsoft JhengHei UI", 8.5f, _dpiScale, FontStyle.Bold))
                {
                    for (int i = 0; i < _toolbarButtons.Count; ++i)
                    {
                        ToolbarTabButton tb = _toolbarButtons[i];
                        Size lblSz = TextRenderer.MeasureText(tb.Text, tabFont, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
                        if (tb.ClientSize.Width + 2 < lblSz.Width + S(6))
                        {
                            throw new Exception("Toolbar tab '" + tb.Text + "' truncated at Preferences[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]: width=" + tb.ClientSize.Width + ", labelW=" + lblSz.Width);
                        }
                        if (tb.ClientSize.Height < S(16) + lblSz.Height + S(8))
                        {
                            throw new Exception("Toolbar tab '" + tb.Text + "' too short at Preferences[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]: height=" + tb.ClientSize.Height);
                        }
                    }
                }

                for (int p = 0; p < _pages.Count; ++p)
                {
                    SelectPageByIndexForTest(p);
                    PerformLayout();
                    Application.DoEvents();
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=" + p + ",scale=" + scaleStr + "]",
                        _dpiScale);
                    if (p == 4 && _phraseGrid != null && _phraseGrid.RowTemplate != null)
                    {
                        int expectedRowH = Math.Max(24, S(28));
                        if (_phraseGrid.RowTemplate.Height != expectedRowH)
                        {
                            throw new Exception("Phrase grid RowTemplate.Height mismatch at Preferences[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]: got " + _phraseGrid.RowTemplate.Height + ", expected " + expectedRowH);
                        }
                        for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                        {
                            if (!_phraseGrid.Rows[r].IsNewRow && _phraseGrid.Rows[r].Height != expectedRowH)
                            {
                                throw new Exception("Phrase grid row[" + r + "].Height mismatch at Preferences[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]: got " + _phraseGrid.Rows[r].Height + ", expected " + expectedRowH);
                            }
                        }
                    }
                }

                // Also verify Tab 0 (General) with Caps Lock toggle active + hotkey collision notice
                string origAlphaForLayout = _cmbAlphaToggleKey != null ? SelectedComboKey(_cmbAlphaToggleKey, "") : "";
                bool origCommitAsciiForLayout = _chkShiftCommitRawAscii != null && _chkShiftCommitRawAscii.Checked;
                try
                {
                    SelectPage(_tabGeneral);
                    if (_cmbAlphaToggleKey != null)
                    {
                        SelectComboByKey(_cmbAlphaToggleKey, "CapsLock");
                    }
                    ShowHotkeyCollisionNotice(T("快捷鍵衝突測試訊息", "快捷键冲突测试消息", "Shortcut conflict test notice"), true);
                    PerformLayout();
                    Application.DoEvents();
                    if (IsInitialModeComboEnabledForTest() || !IsInitialModeCapsHintVisibleForTest())
                    {
                        throw new Exception("InitialInputMode lock/hint state mismatch at PreferencesForm[" + _lang + "," + variantTag + ",tab=0-capsLockHint,scale=" + scaleStr + "]");
                    }
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=0-capsLockHint,scale=" + scaleStr + "]",
                        _dpiScale);
                }
                finally
                {
                    bool prevSup = _suppressDirty;
                    _suppressDirty = true;
                    try
                    {
                        if (_cmbAlphaToggleKey != null) SelectComboByKey(_cmbAlphaToggleKey, origAlphaForLayout);
                        if (_chkShiftCommitRawAscii != null) _chkShiftCommitRawAscii.Checked = origCommitAsciiForLayout;
                        RefreshAlphaToggleDependentStates();
                        ShowHotkeyCollisionNotice(string.Empty, false);
                    }
                    finally
                    {
                        _suppressDirty = prevSup;
                    }
                }

                // Verify Tab 1 (Smart Cantonese) with numeric tone hint + Footer Sandbox drawer open
                bool origCantoTonesLayout = _chkCantoNumericTones != null && _chkCantoNumericTones.Checked;
                try
                {
                    SelectPage(_tabCantonese);
                    if (_chkCantoNumericTones != null) _chkCantoNumericTones.Checked = true;
                    ToggleSandboxDrawer(true);
                    PerformLayout();
                    Application.DoEvents();
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=1-toneHint+sandbox,scale=" + scaleStr + "]",
                        _dpiScale);
                }
                finally
                {
                    ToggleSandboxDrawer(false);
                    bool prevSup = _suppressDirty;
                    _suppressDirty = true;
                    try
                    {
                        if (_chkCantoNumericTones != null) _chkCantoNumericTones.Checked = origCantoTonesLayout;
                        RefreshCantoneseToneHint();
                    }
                    finally
                    {
                        _suppressDirty = prevSup;
                    }
                }

                // Verify Tab 2 (Mixed & Tables) across BlendedMixed, NewYale, Cangjie 5 HK, and 5-Stroke contextual panes
                SelectPage(_tabMixedAndTables);
                if (SelectGenericModuleForTest("Generic-NewYale-cin"))
                {
                    PerformLayout();
                    Application.DoEvents();
                    if (IsStroke5NumpadGroupVisibleForTest())
                    {
                        throw new Exception("Stroke5 G6 Numpad GroupBox unexpectedly visible on NewYale at PreferencesForm[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]");
                    }
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=2-newYale,scale=" + scaleStr + "]",
                        _dpiScale);
                }
                if (SelectGenericModuleForTest("Generic-cj5-hk-cin"))
                {
                    PerformLayout();
                    Application.DoEvents();
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=2-cj5hk,scale=" + scaleStr + "]",
                        _dpiScale);
                }
                if (SelectGenericModuleForTest("Generic-stroke5-cin"))
                {
                    PerformLayout();
                    Application.DoEvents();
                    if (!IsStroke5NumpadGroupVisibleForTest())
                    {
                        throw new Exception("Stroke5 G6 Numpad GroupBox was not visible at PreferencesForm[" + _lang + "," + variantTag + ",tab=2-stroke5Numpad,scale=" + scaleStr + "]");
                    }
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=2-stroke5Numpad,scale=" + scaleStr + "]",
                        _dpiScale);
                }
                SelectGenericModuleForTest("BlendedMixed");

                // Verify Tab 3 (Pinyin / Phonetic) across all 3 segmented sub-views
                SelectPage(_tabPhonetic);
                foreach (string phView in new[] { "Pinyin", "SmartBpmf", "TradBpmf" })
                {
                    SelectPhoneticSubView(phView);
                    PerformLayout();
                    Application.DoEvents();
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=3-" + phView + ",scale=" + scaleStr + "]",
                        _dpiScale);
                }
                SelectPhoneticSubView("Pinyin");

                // Also verify Tab 7 (About) zero-clip layout when Update Available buttons + longer status text are active
                SelectPage(_tabAbout);
                SetSimulatedUpdateAvailableForTest("1.2.1", "https://github.com/keithligh/KeyKeyWin/releases/tag/v1.2.1");
                PerformLayout();
                Application.DoEvents();
                WinFormsDpiHelper.VerifyNoClippedControls(
                    this,
                    "PreferencesForm[" + _lang + "," + variantTag + ",tab=7-updateAvailable,scale=" + scaleStr + "]",
                    _dpiScale);
                ResetUpdateUiForTest();
            };

            bool seededLayoutPhrase = false;
            const string layoutProbePhrase = "\u5514\u8A72\u6652";
            const string layoutProbeReading = "\u7CB5:m,goi,saai";
            try
            {
                if (PhraseNative.KeyKeyPhrase_GetCount(_userPhraseDbPath) == 0 &&
                    PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, layoutProbePhrase, layoutProbeReading) != 0)
                {
                    seededLayoutPhrase = true;
                    if (_phraseGridLoaded)
                    {
                        RefreshPhraseGrid();
                    }
                }
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                string curVer = UpdateChecker.GetCurrentVersion();
                if (string.IsNullOrEmpty(Text) || Text.IndexOf(curVer, StringComparison.Ordinal) < 0)
                {
                    throw new Exception("PreferencesForm title missing current version '" + curVer + "' at lang=" + _lang + ": got '" + Text + "'");
                }
                Size defaultSize = Size;
                if (_testDpiScale.HasValue)
                {
                    Size expectedDefault = SSize(880, 690);
                    Size expectedMin = SSize(840, 620);
                    if (Size != expectedDefault || MinimumSize != expectedMin)
                    {
                        throw new Exception("Simulated DPI canvas clamped at scale=" + _dpiScale.ToString("0.00", CultureInfo.InvariantCulture) + ": size=" + Size + " (expected " + expectedDefault + "), min=" + MinimumSize + " (expected " + expectedMin + ")");
                    }
                }
                verifyAllViews("default");

                // Exercise MinimumSize (840x620 DIPs) to guarantee zero clipping when user shrinks window
                Size = MinimumSize;
                PerformLayout();
                Application.DoEvents();
                verifyAllViews("minSize");
                Size = defaultSize;
                PerformLayout();
                Application.DoEvents();

                // Exercise live Per-Monitor DPI rescale round-trip (1.0x -> 1.5x -> 1.0x)
                if (_testDpiScale.HasValue && Math.Abs(_testDpiScale.Value - 1.0f) < 0.01f)
                {
                    WinFormsDpiHelper.RescaleFormForTest(this, 1.0f, 1.5f, ref _dpiScale, _fonts, 840, 620, () =>
                    {
                        RefreshDpiBitmaps();
                        FitAllComboBoxes();
                        FitModuleListExactRows();
                        if (_previewPanel != null) _previewPanel.Invalidate();
                    });
                    Application.DoEvents();
                    verifyAllViews("dpiRescale150");
                    if (_phraseGrid != null)
                    {
                        SelectPageByIndexForTest(4);
                        PerformLayout();
                        Application.DoEvents();
                        if (_phraseGrid.ColumnHeadersDefaultCellStyle.Font == null ||
                            _phraseGrid.ColumnHeadersDefaultCellStyle.Font.Height <= 0)
                        {
                            throw new Exception("Phrase grid header font invalid after 1.0x->1.5x DPI rescale.");
                        }
                        using (var gridBmp = new Bitmap(Math.Max(1, _phraseGrid.Width), Math.Max(1, _phraseGrid.Height)))
                        {
                            _phraseGrid.DrawToBitmap(gridBmp, new Rectangle(0, 0, gridBmp.Width, gridBmp.Height));
                            int usedH = _phraseGrid.ColumnHeadersHeight + (_phraseGrid.Rows.Count * Math.Max(24, S(28)));
                            if (gridBmp.Width > 16 && gridBmp.Height > usedH + 24)
                            {
                                Color bottomPx = gridBmp.GetPixel(gridBmp.Width / 2, gridBmp.Height - 6);
                                if (bottomPx.R < 250 || bottomPx.G < 250 || bottomPx.B < 250)
                                {
                                    throw new Exception("Phrase grid bottom viewport unpainted after DPI rescale (RGB=" + bottomPx.R + "," + bottomPx.G + "," + bottomPx.B + ").");
                                }
                            }
                        }
                    }

                    // Simulate 1024x768 monitor WM_GETMINMAXINFO clamping (SM_CXMAXTRACK = 1036px) at 1.5x DPI
                    // so multi-line GroupBox wrapping regressions are caught locally as well as on headless CI runners.
                    Size rescaledSize = Size;
                    MinimumSize = Size.Empty;
                    Size = new Size(Math.Min(rescaledSize.Width, 1036), Math.Min(rescaledSize.Height, 768));
                    PerformLayout();
                    Application.DoEvents();
                    verifyAllViews("dpiRescale150_compact1024");
                    Size = rescaledSize;
                    MinimumSize = WinFormsDpiHelper.ScaleSize(840, 620, _dpiScale);
                    PerformLayout();
                    Application.DoEvents();

                    WinFormsDpiHelper.RescaleFormForTest(this, 1.5f, 1.0f, ref _dpiScale, _fonts, 840, 620, () =>
                    {
                        RefreshDpiBitmaps();
                        FitAllComboBoxes();
                        FitModuleListExactRows();
                        if (_previewPanel != null) _previewPanel.Invalidate();
                    });
                    Application.DoEvents();
                    verifyAllViews("dpiRoundTrip100");
                    if (_phraseGrid != null)
                    {
                        SelectPageByIndexForTest(4);
                        PerformLayout();
                        Application.DoEvents();
                        using (var gridBmp = new Bitmap(Math.Max(1, _phraseGrid.Width), Math.Max(1, _phraseGrid.Height)))
                        {
                            _phraseGrid.DrawToBitmap(gridBmp, new Rectangle(0, 0, gridBmp.Width, gridBmp.Height));
                            int usedH = _phraseGrid.ColumnHeadersHeight + (_phraseGrid.Rows.Count * Math.Max(24, S(28)));
                            if (gridBmp.Width > 16 && gridBmp.Height > usedH + 24)
                            {
                                Color bottomPx = gridBmp.GetPixel(gridBmp.Width / 2, gridBmp.Height - 6);
                                if (bottomPx.R < 250 || bottomPx.G < 250 || bottomPx.B < 250)
                                {
                                    throw new Exception("Phrase grid bottom viewport unpainted after DPI rescale (RGB=" + bottomPx.R + "," + bottomPx.G + "," + bottomPx.B + ").");
                                }
                            }
                        }
                    }
                }

                WinFormsDpiHelper.DpiFontBag exclFonts;
                using (Form exclDlg = CreateExcludedPhrasesDialog(out exclFonts))
                {
                    string scaleStr = _dpiScale.ToString("0.00", CultureInfo.InvariantCulture);
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(exclDlg);
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            exclDlg,
                            "ExcludedPhrasesDialog[" + _lang + ",default,scale=" + scaleStr + "]",
                            _dpiScale);

                        exclDlg.Size = exclDlg.MinimumSize;
                        exclDlg.PerformLayout();
                        Application.DoEvents();
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            exclDlg,
                            "ExcludedPhrasesDialog[" + _lang + ",minSize,scale=" + scaleStr + "]",
                            _dpiScale);

                        if (_testDpiScale.HasValue && Math.Abs(_testDpiScale.Value - 1.0f) < 0.01f)
                        {
                            float exclScale = 1.0f;
                            WinFormsDpiHelper.RescaleFormForTest(exclDlg, 1.0f, 1.5f, ref exclScale, exclFonts, 460, 320, null);
                            Application.DoEvents();
                            using (var dlgBmp = new Bitmap(Math.Max(1, exclDlg.Width), Math.Max(1, exclDlg.Height)))
                            {
                                exclDlg.DrawToBitmap(dlgBmp, new Rectangle(0, 0, dlgBmp.Width, dlgBmp.Height));
                            }
                            WinFormsDpiHelper.VerifyNoClippedControls(
                                exclDlg,
                                "ExcludedPhrasesDialog[" + _lang + ",dpiRescale150,scale=1.50]",
                                exclScale);

                            WinFormsDpiHelper.RescaleFormForTest(exclDlg, 1.5f, 1.0f, ref exclScale, exclFonts, 460, 320, null);
                            Application.DoEvents();
                            using (var dlgBmp = new Bitmap(Math.Max(1, exclDlg.Width), Math.Max(1, exclDlg.Height)))
                            {
                                exclDlg.DrawToBitmap(dlgBmp, new Rectangle(0, 0, dlgBmp.Width, dlgBmp.Height));
                            }
                        }
                    }
                    finally
                    {
                        exclDlg.Hide();
                    }
                }

                using (Form editDlg = CreateEditPhraseDialog(new PhraseRowKey("\u771F\u4FC2", "\u7CB5:zan,hai")))
                {
                    string scaleStr = _dpiScale.ToString("0.00", CultureInfo.InvariantCulture);
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(editDlg);
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            editDlg,
                            "EditPhraseDialog[" + _lang + ",default,scale=" + scaleStr + "]",
                            _dpiScale);

                        editDlg.Size = editDlg.MinimumSize;
                        editDlg.PerformLayout();
                        Application.DoEvents();
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            editDlg,
                            "EditPhraseDialog[" + _lang + ",minSize,scale=" + scaleStr + "]",
                            _dpiScale);
                    }
                    finally
                    {
                        editDlg.Hide();
                    }
                }
            }
            finally
            {
                if (seededLayoutPhrase)
                {
                    PhraseNative.KeyKeyPhrase_DeletePhrase(_userPhraseDbPath, layoutProbePhrase, layoutProbeReading);
                    if (_phraseGridLoaded)
                    {
                        RefreshPhraseGrid();
                    }
                }
                Hide();
            }
        }
    }
}
